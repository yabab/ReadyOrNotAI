#include "hook.h"

#include <MinHook.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <exception>

#include "events.h"
#include "log.h"
#include "mission.h"
#include "natives.h"
#include "officers.h"
#include "orders.h"
#include "routes.h"
#include "sdk.h"

namespace mod {
namespace {

// The exe the SDK in research\sdk was generated from. A game update changes these, and
// every offset with them, so anything else gets no hook at all.
constexpr DWORD kBuildStamp = 0xfcc93679;
constexpr DWORD kImageSize = 0x9722000;

using ProcessEventFn = void(__fastcall*)(const SDK::UObject*, SDK::UFunction*, void*);

ProcessEventFn g_original = nullptr;
DWORD g_gameThread = 0;
std::atomic<bool> g_disabled{false};
bool g_busy = false;  // game thread only: our own calls into the engine re-enter the detour

int ReportFault(const char* where, EXCEPTION_POINTERS* info) {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto at = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    LogAlways("FAULT in %s: code %08lx at %p (game base %p, offset %llx)", where, info->ExceptionRecord->ExceptionCode,
              info->ExceptionRecord->ExceptionAddress, reinterpret_cast<void*>(base),
              static_cast<unsigned long long>(at - base));
    return EXCEPTION_EXECUTE_HANDLER;
}

bool GuardedCpp(const SDK::UObject* object, SDK::UFunction* function, void* params) {
    try {
        return OnProcessEvent(object, function, params);
    } catch (const std::exception& error) {
        LogAlways("C++ exception: %s", error.what());
    } catch (...) {
        LogAlways("Unknown C++ exception");
    }
    Disable("exception");
    return false;
}

bool Guarded(const SDK::UObject* object, SDK::UFunction* function, void* params) {
    __try {
        return GuardedCpp(object, function, params);
    } __except (ReportFault("event handler", GetExceptionInformation())) {
        Disable("access violation");
        return false;
    }
}

bool CallCpp(bool (*body)(void*), void* context) {
    try {
        return body(context);
    } catch (const std::exception& error) {
        LogAlways("C++ exception: %s", error.what());
    } catch (...) {
        LogAlways("Unknown C++ exception");
    }
    Disable("exception");
    return false;
}

bool Call(bool (*body)(void*), void* context) {
    __try {
        return CallCpp(body, context);
    } __except (ReportFault("detour", GetExceptionInformation())) {
        Disable("access violation");
        return false;
    }
}

void __fastcall Detour(const SDK::UObject* object, SDK::UFunction* function, void* params) {
    if (object && function && !g_busy && GetCurrentThreadId() == g_gameThread &&
        !g_disabled.load(std::memory_order_relaxed)) {
        g_busy = true;
        const bool swallow = Guarded(object, function, params);
        g_busy = false;
        if (swallow) return;
    }
    g_original(object, function, params);
}

bool SameBuild() {
    const auto base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp == kBuildStamp && nt->OptionalHeader.SizeOfImage == kImageSize) return true;
    LogAlways("This NeoAI is for Ready or Not v1.6.1, not this build (stamp %08lx, size %08lx): the game is stock.",
              nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
    return false;
}

struct WindowSearch {
    DWORD process;
    DWORD thread;
};

BOOL CALLBACK FindUnrealWindow(HWND window, LPARAM param) {
    auto* search = reinterpret_cast<WindowSearch*>(param);
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(window, &process);
    wchar_t name[64];
    if (process != search->process || !GetClassNameW(window, name, 64) || wcscmp(name, L"UnrealWindow") != 0) return TRUE;
    search->thread = thread;
    return FALSE;
}

// Unreal pumps window messages on the game thread, so the window's owner is that thread.
DWORD WaitForGameThread() {
    WindowSearch search{GetCurrentProcessId(), 0};
    for (int i = 0; i < 1200 && !search.thread; ++i) {
        EnumWindows(FindUnrealWindow, reinterpret_cast<LPARAM>(&search));
        if (!search.thread) Sleep(500);
    }
    return search.thread;
}

// True once some live object's vtable holds ProcessEvent where the SDK says it is.
bool VtableMatches(const void* target) {
    __try {
        auto* objects = SDK::UObject::GObjects.GetTypedPtr();
        const int count = objects->Num();
        for (int i = 0; i < count && i < 2000; ++i) {
            const SDK::UObject* object = objects->GetByIndex(i);
            if (!object) continue;
            void* const* table = *reinterpret_cast<void* const* const*>(object);
            if (table && table[SDK::Offsets::ProcessEventIdx] == target) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

}  // namespace

bool InstallHook() {
    if (!SameBuild()) return false;

    g_gameThread = WaitForGameThread();
    if (!g_gameThread) {
        LogAlways("The game window never appeared, not hooking");
        return false;
    }

    auto* target = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) +
                                           SDK::Offsets::ProcessEvent);
    bool verified = false;
    for (int i = 0; i < 600 && !(verified = VtableMatches(target)); ++i) Sleep(500);
    if (!verified) {
        LogAlways("ProcessEvent is not where the SDK says it is, not hooking");
        return false;
    }

    if (MH_Initialize() != MH_OK ||
        MH_CreateHook(target, reinterpret_cast<void*>(&Detour), reinterpret_cast<void**>(&g_original)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        LogAlways("MinHook failed, not hooking");
        return false;
    }
    Log("Hooked ProcessEvent, game thread %lu", g_gameThread);
    InstallNativeHooks();
    mission::InstallHooks();
    orders::InstallHooks();
    officers::InstallHooks();
    routes::InstallHooks();
    return true;
}

bool Guard(bool (*body)(void*), void* context) {
    if (g_busy || GetCurrentThreadId() != g_gameThread || g_disabled.load(std::memory_order_relaxed)) return false;
    g_busy = true;
    const bool result = Call(body, context);
    g_busy = false;
    return result;
}

void AsTheGame(void (*body)(void*), void* context) {
    if (GetCurrentThreadId() != g_gameThread) return;
    const bool busy = g_busy;
    g_busy = false;
    body(context);
    g_busy = busy;
}

void Disable(const char* reason) {
    if (g_disabled.exchange(true)) return;
    LogAlways("NeoAI disabled for this session: %s. Stock AI continues.", reason);
    SetSuspectCoverCap(true);
}

bool Disabled() {
    return g_disabled.load(std::memory_order_relaxed);
}

}  // namespace mod
