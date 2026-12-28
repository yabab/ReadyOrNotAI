// Thread-safe line logging to NeoAI\neoai.log, next to the DLL.
#pragma once

#include <string>

namespace mod {

void LogOpen(const std::wstring& path);
// Off, as the mod ships ([Debug] Log=0): only LogAlways is written.
void LogEverything(bool on);
void Log(_Printf_format_string_ const char* format, ...);
// For what says NeoAI, or a part of it, is not working: written even with [Debug] Log=0.
void LogAlways(_Printf_format_string_ const char* format, ...);

}  // namespace mod
