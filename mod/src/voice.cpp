#include "voice.h"

#include <MinHook.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <neoai/orders.h>

#include "log.h"
#include "sdk.h"

namespace mod::voice {
namespace {

namespace core = neoai::orders;

// FMOD's core API, as far as it is used here (fmod_common.h).
using Result = int;
using Mode = unsigned int;
constexpr Result kOk = 0;
constexpr Mode kOpenUser = 0x400, kOpenMemory = 0x800, kOpenMemoryPoint = 0x10000000;
constexpr Mode kCreateStream = 0x80, kCreateSample = 0x100, kCreateCompressed = 0x200, kNonBlocking = 0x10000;
constexpr unsigned int kPcmBytes = 4;  // FMOD_TIMEUNIT_PCMBYTES
constexpr int kFormatPcm16 = 2;        // FMOD_SOUND_FORMAT_PCM16
// FMOD_CREATESOUNDEXINFO: its size, then the length of a sound in memory. The rest zero.
constexpr std::size_t kExInfoSize = 224;

using CreateFn = Result(__fastcall*)(void* system, const char* name, Mode mode, void* info, void** sound);
using FormatFn = Result(__stdcall*)(void* sound, int* type, int* format, int* channels, int* bits);
using DefaultsFn = Result(__stdcall*)(void* sound, float* frequency, int* priority);
using LengthFn = Result(__stdcall*)(void* sound, unsigned int* length, unsigned int unit);
using LockFn = Result(__stdcall*)(void* sound, unsigned int offset, unsigned int length, void** first, void** second,
                                  unsigned int* firstLength, unsigned int* secondLength);
using UnlockFn = Result(__stdcall*)(void* sound, void* first, void* second, unsigned int firstLength,
                                    unsigned int secondLength);
using ReleaseFn = Result(__stdcall*)(void* sound);

CreateFn g_create = nullptr;
FormatFn g_format = nullptr;
DefaultsFn g_defaults = nullptr;
LengthFn g_length = nullptr;
LockFn g_lock = nullptr;
UnlockFn g_unlock = nullptr;
ReleaseFn g_release = nullptr;

// The recording asked for, and until when (GetTickCount64): FMOD loads it on its own
// thread.
std::atomic<int> g_member{-1};
std::atomic<std::uint64_t> g_until{0};
bool g_tried = false, g_ready = false;

// The samples of the recording at `name`, from the codename on, as a WAV. Empty when it
// cannot be had.
std::vector<std::uint8_t> Cut(void* system, const char* name, Mode mode, int startMs) {
    std::vector<std::uint8_t> wav;
    void* whole = nullptr;
    const Mode decode = (mode & ~(kNonBlocking | kCreateStream | kCreateCompressed)) | kCreateSample;
    if (g_create(system, name, decode, nullptr, &whole) != kOk || !whole) return wav;
    int type = 0, format = 0, channels = 0, bits = 0, priority = 0;
    float rate = 0;
    unsigned int length = 0;
    if (g_format(whole, &type, &format, &channels, &bits) == kOk && format == kFormatPcm16 &&
        g_defaults(whole, &rate, &priority) == kOk && g_length(whole, &length, kPcmBytes) == kOk && length) {
        void *first = nullptr, *second = nullptr;
        unsigned int firstLength = 0, secondLength = 0;
        if (g_lock(whole, 0, length, &first, &second, &firstLength, &secondLength) == kOk) {
            wav = core::WavFrom(static_cast<const std::uint8_t*>(first), firstLength, static_cast<int>(rate), channels,
                                startMs, 10);
            g_unlock(whole, first, second, firstLength, secondLength);
        }
    }
    g_release(whole);
    return wav;
}

// Whether `name` is the recording asked for, and if so `sound` made of its end only.
bool Replace(void* system, const char* name, Mode mode, void** sound) {
    const int member = g_member.load();
    if (member < 0 || !name || (mode & (kOpenMemory | kOpenMemoryPoint | kOpenUser))) return false;
    if (GetTickCount64() > g_until.load()) {
        g_member = -1;
        return false;
    }
    const int start = core::CodenameStart(name, member);
    if (start < 0) return false;
    g_member = -1;  // once: the decoding below comes through here again
    const std::vector<std::uint8_t> wav = Cut(system, name, mode, start);
    if (wav.empty()) {
        Log("Orders: could not cut %s: the whole line is said", name);
        return false;
    }
    std::uint8_t info[kExInfoSize] = {};
    const std::int32_t size = static_cast<std::int32_t>(kExInfoSize);
    const std::uint32_t bytes = static_cast<std::uint32_t>(wav.size());
    std::memcpy(info, &size, sizeof size);
    std::memcpy(info + 4, &bytes, sizeof bytes);
    const Mode memory = (mode & ~(kNonBlocking | kCreateStream | kCreateCompressed)) | kCreateSample | kOpenMemory;
    void* cut = nullptr;
    const Result made = g_create(system, reinterpret_cast<const char*>(wav.data()), memory, info, &cut);
    if (made != kOk || !cut) {
        Log("Orders: FMOD would not take the cut line (%d): the whole line is said", made);
        return false;
    }
    *sound = cut;
    const char* slash = std::strrchr(name, '/');
    Log("Orders: the player says '%s' (%s from %d ms)", core::MemberName(member), slash ? slash + 1 : name, start);
    return true;
}

bool ReplaceCpp(void* system, const char* name, Mode mode, void** sound) {
    try {
        return Replace(system, name, mode, sound);
    } catch (...) {
        return false;
    }
}

// A fault here leaves the sound as the game asked for it.
bool Guarded(void* system, const char* name, Mode mode, void** sound) {
    __try {
        return ReplaceCpp(system, name, mode, sound);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_member = -1;
        g_ready = false;
        LogAlways("FAULT cutting a voice line: the codenames are not said until the game restarts");
        return false;
    }
}

Result __fastcall CreateDetour(void* system, const char* name, Mode mode, void* info, void** sound) {
    if (g_member.load() >= 0 && sound && Guarded(system, name, mode, sound)) return kOk;
    return g_create(system, name, mode, info, sound);
}

template <class Fn>
bool Export(HMODULE module, Fn& out, const char* name) {
    out = reinterpret_cast<Fn>(GetProcAddress(module, name));
    return out != nullptr;
}

bool Install() {
    // The FMOD plugin delay-loads it: it is there once the game has made a sound.
    const HMODULE module = GetModuleHandleW(L"fmod.dll");
    if (!module) return false;
    void* create = reinterpret_cast<void*>(GetProcAddress(
        module,
        "?createSound@System@FMOD@@QEAA?AW4FMOD_RESULT@@PEBDIPEAUFMOD_CREATESOUNDEXINFO@@PEAPEAVSound@2@@Z"));
    const bool found = create && Export(module, g_format, "FMOD_Sound_GetFormat") &&
                       Export(module, g_defaults, "FMOD_Sound_GetDefaults") &&
                       Export(module, g_length, "FMOD_Sound_GetLength") && Export(module, g_lock, "FMOD_Sound_Lock") &&
                       Export(module, g_unlock, "FMOD_Sound_Unlock") &&
                       Export(module, g_release, "FMOD_Sound_Release");
    if (!found || MH_CreateHook(create, reinterpret_cast<void*>(&CreateDetour), reinterpret_cast<void**>(&g_create)) !=
                      MH_OK ||
        MH_EnableHook(create) != MH_OK) {
        LogAlways("Could not hook FMOD's createSound: the player keeps the game's team lines");
        return false;
    }
    Log("Detoured FMOD's createSound");
    return true;
}

}  // namespace

bool Ready() {
    if (g_tried) return g_ready;
    if (!GetModuleHandleW(L"fmod.dll")) return false;  // ask again later
    g_tried = true;
    g_ready = Install();
    return g_ready;
}

void SayCodename(SDK::AReadyOrNotCharacter* player, int member) {
    const std::string line = core::CodenameLine(member);
    if (!player || line.empty() || !Ready()) return;
    g_until = GetTickCount64() + 3000;
    g_member = member;
    const std::wstring wide(line.begin(), line.end());
    if (!player->PlayRawVO(SDK::FString(wide.c_str()), SDK::FString(L""), true)) {
        g_member = -1;
        Log("Orders: the player would not say %s", line.c_str());
    }
}

}  // namespace mod::voice
