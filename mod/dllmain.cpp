// NeoAI.dll entry point. For now it only proves that our code loads inside the game.
#include <windows.h>

#include <cstdio>

namespace {

DWORD WINAPI Start(LPVOID module) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(static_cast<HMODULE>(module), path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return 0;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"neoai.log");

    FILE* log = nullptr;
    if (_wfopen_s(&log, path, L"w") == 0 && log) {
        fprintf(log, "NeoAI loaded. Game image base: %p\n", static_cast<void*>(GetModuleHandleW(nullptr)));
        fclose(log);
    }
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
