add_library(NeoAI SHARED dllmain.cpp)
target_link_libraries(NeoAI PRIVATE minhook)
