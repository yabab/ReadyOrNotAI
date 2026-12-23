add_library(version_proxy SHARED proxy.cpp stubs.asm version.def)
set_target_properties(version_proxy PROPERTIES OUTPUT_NAME version)
