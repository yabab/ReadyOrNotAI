// version.dll proxy. The game imports version.dll, so Windows loads this copy from
// Binaries\Win64 first. It forwards every export to the system DLL and then loads
// the DLLs listed in NeoAI\load.txt. Coexists with UE4SS, which proxies dwmapi.dll.
#include <windows.h>

#include <cstdio>
#include <string>

extern "C" void* g_real[17] = {};

namespace {

constexpr const char* kExports[17] = {
    "GetFileVersionInfoA",     "GetFileVersionInfoByHandle", "GetFileVersionInfoExA",
    "GetFileVersionInfoExW",   "GetFileVersionInfoSizeA",    "GetFileVersionInfoSizeExA",
    "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",  "GetFileVersionInfoW",
    "VerFindFileA",            "VerFindFileW",               "VerInstallFileA",
    "VerInstallFileW",         "VerLanguageNameA",           "VerLanguageNameW",
    "VerQueryValueA",          "VerQueryValueW",
};

bool LoadRealVersionDll() {
    wchar_t path[MAX_PATH];
    const UINT length = GetSystemDirectoryW(path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    const std::wstring real = std::wstring(path) + L"\\version.dll";
    const HMODULE module = LoadLibraryW(real.c_str());
    if (!module) return false;
    for (int i = 0; i < 17; ++i) g_real[i] = reinterpret_cast<void*>(GetProcAddress(module, kExports[i]));
    return true;
}

std::wstring ExeDirectory() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring full(path);
    return full.substr(0, full.find_last_of(L'\\'));
}

DWORD WINAPI LoadMods(LPVOID) {
    const std::wstring root = ExeDirectory() + L"\\NeoAI\\";
    FILE* list = nullptr;
    if (_wfopen_s(&list, (root + L"load.txt").c_str(), L"r") != 0 || !list) return 0;

    FILE* log = nullptr;
    _wfopen_s(&log, (root + L"loader.log").c_str(), L"w");

    char line[260];
    while (fgets(line, sizeof(line), list)) {
        std::string name(line);
        name.erase(name.find_last_not_of(" \t\r\n") + 1);
        if (name.empty() || name[0] == '#' || name[0] == ';') continue;

        const std::wstring dll = root + std::wstring(name.begin(), name.end());
        const HMODULE module = LoadLibraryW(dll.c_str());
        if (log) {
            fprintf(log, "%s: %s (error %lu)\n", name.c_str(), module ? "loaded" : "FAILED",
                    module ? 0 : GetLastError());
            fflush(log);
        }
    }
    fclose(list);
    if (log) fclose(log);
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (!LoadRealVersionDll()) return FALSE;
        // The thread starts after the loader lock is released, so LoadLibrary is safe there.
        if (const HANDLE thread = CreateThread(nullptr, 0, LoadMods, nullptr, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
