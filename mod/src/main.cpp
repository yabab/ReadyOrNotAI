// NeoAI.dll entry point, loaded by the version.dll proxy.
#include <windows.h>

#include <string>

#include "config.h"
#include "hook.h"
#include "log.h"

namespace {

DWORD WINAPI Start(LPVOID module) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(static_cast<HMODULE>(module), path, MAX_PATH);
    std::wstring folder(path);
    folder.erase(folder.find_last_of(L'\\') + 1);

    mod::LogOpen(folder + L"neoai.log");
    mod::LogAlways("NeoAI loaded (built " __DATE__ " " __TIME__ ")");
    mod::ConfigInit(folder + L"NeoAI.ini");
    if (!mod::Cfg().enabled) {
        mod::LogAlways("Enabled=0 in NeoAI.ini: not hooking");
        return 0;
    }
    mod::InstallHook();
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (const HANDLE thread = CreateThread(nullptr, 0, Start, module, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
