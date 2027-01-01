#include "parts.h"

#include <windows.h>

#include <cstdint>
#include <cwchar>
#include <exception>

#include "log.h"

namespace mod::parts {
namespace {

constexpr const char* kNames[kParts] = {"tactics", "rooms", "throwing", "cover fire", "defiance",
                                        "ambush", "doors", "routes",
                                        "the trigger", "aim and dodging", "hiding", "lights", "vips",
                                        "loud music", "random fire", "breach grenades", "charges"};

bool g_off[kParts] = {};
bool g_faultNext[kParts] = {};
const char* g_step = "";

int ReportFault(Part part, const EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    HMODULE module = nullptr;  // the game, or NeoAI itself
    wchar_t path[MAX_PATH] = L"?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<const wchar_t*>(record.ExceptionAddress), &module)) {
        GetModuleFileNameW(module, path, MAX_PATH);
    }
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    const bool memory = record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2;
    LogAlways("FAULT in %s at step '%s': code %08lx at %ls+%llx, touching %llx", kNames[static_cast<int>(part)], g_step,
              record.ExceptionCode, slash ? slash + 1 : path,
              static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress) -
                                              reinterpret_cast<std::uintptr_t>(module)),
              memory ? static_cast<unsigned long long>(record.ExceptionInformation[1]) : 0ULL);
    return EXCEPTION_EXECUTE_HANDLER;
}

bool RunCpp(Part part, void (*body)(void*), void* context) {
    try {
        body(context);
        return true;
    } catch (const std::exception& error) {
        LogAlways("C++ exception in %s at step '%s': %s", kNames[static_cast<int>(part)], g_step, error.what());
    } catch (...) {
        LogAlways("Unknown C++ exception in %s at step '%s'", kNames[static_cast<int>(part)], g_step);
    }
    return false;
}

// A fault skips destructors on the way out: memory may be lost, nothing is held.
bool Shield(Part part, void (*body)(void*), void* context) {
    __try {
        return RunCpp(part, body, context);
    } __except (ReportFault(part, GetExceptionInformation())) {
        return false;
    }
}

void Fault(void*) {
    volatile int* nowhere = nullptr;
    *nowhere = 1;
}

}  // namespace

const char* Name(Part part) {
    return kNames[static_cast<int>(part)];
}

bool On(Part part) {
    return !g_off[static_cast<int>(part)];
}

void At(const char* step) {
    g_step = step;
}

bool Cleanup(Part part, const char* step, void (*body)(void*), void* context) {
    const int which = static_cast<int>(part);
    const char* outer = g_step;
    g_step = step;
    bool ran = true;
    if (g_faultNext[which]) {
        g_faultNext[which] = false;
        ran = Shield(part, &Fault, nullptr);
    }
    ran = ran && Shield(part, body, context);
    g_step = outer;
    if (!ran && !g_off[which]) {
        g_off[which] = true;
        LogAlways("The %s part of NeoAI is off until the game restarts; the rest keeps running", kNames[which]);
    }
    return ran;
}

bool Run(Part part, const char* step, void (*body)(void*), void* context) {
    return On(part) && Cleanup(part, step, body, context);
}

void FaultNext(Part part) {
    g_faultNext[static_cast<int>(part)] = true;
}

}  // namespace mod::parts
