#include "log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace mod {
namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
ULONGLONG g_start = 0;
long g_bytes = 0;
constexpr long kMaxBytes = 16 * 1024 * 1024;  // a runaway message must not fill the disk

}  // namespace

void LogOpen(const std::wstring& path) {
    std::lock_guard lock(g_mutex);
    if (g_file) return;
    g_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    g_start = GetTickCount64();
}

void Log(const char* format, ...) {
    std::lock_guard lock(g_mutex);
    if (!g_file || g_bytes > kMaxBytes) return;
    g_bytes += fprintf(g_file, "[%8.2f] ", (GetTickCount64() - g_start) / 1000.0);
    va_list args;
    va_start(args, format);
    g_bytes += vfprintf(g_file, format, args);
    va_end(args);
    g_bytes += fprintf(g_file, "\n");
    fflush(g_file);
}

}  // namespace mod
