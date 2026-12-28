#include "log.h"

#include <windows.h>

#include <atomic>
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
std::atomic<bool> g_everything = false;        // until NeoAI.ini is read

void Write(const char* format, va_list args) {
    std::lock_guard lock(g_mutex);
    if (!g_file || g_bytes > kMaxBytes) return;
    g_bytes += fprintf(g_file, "[%8.2f] ", (GetTickCount64() - g_start) / 1000.0);
    g_bytes += vfprintf(g_file, format, args);
    g_bytes += fprintf(g_file, "\n");
    fflush(g_file);
}

}  // namespace

void LogOpen(const std::wstring& path) {
    std::lock_guard lock(g_mutex);
    if (g_file) return;
    g_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    g_start = GetTickCount64();
}

void LogEverything(bool on) {
    g_everything = on;
}

void Log(const char* format, ...) {
    if (!g_everything) return;
    va_list args;
    va_start(args, format);
    Write(format, args);
    va_end(args);
}

void LogAlways(const char* format, ...) {
    va_list args;
    va_start(args, format);
    Write(format, args);
    va_end(args);
}

}  // namespace mod
