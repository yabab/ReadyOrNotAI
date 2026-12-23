// Thread-safe line logging to NeoAI\neoai.log, next to the DLL.
#pragma once

#include <string>

namespace mod {

void LogOpen(const std::wstring& path);
void Log(_Printf_format_string_ const char* format, ...);

}  // namespace mod
