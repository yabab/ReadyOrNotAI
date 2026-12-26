# The in-game DLL. It compiles against the SDK that `scripts\install.ps1 -Dump` writes to
# research\sdk; only the generated sources the mod calls into are built.
set(NEOAI_SDK_DIR "" CACHE PATH "Dumper-7 CppSDK folder (found under research/sdk when empty)")
if(NOT NEOAI_SDK_DIR)
    file(GLOB sdk_candidates ${CMAKE_SOURCE_DIR}/research/sdk/*/CppSDK)
    if(sdk_candidates)
        list(SORT sdk_candidates)
        list(GET sdk_candidates -1 found_sdk)
    endif()
else()
    set(found_sdk ${NEOAI_SDK_DIR})
endif()

if(NOT found_sdk)
    message(WARNING "No game SDK in research/sdk, NeoAI.dll will not be built. "
                    "Run scripts\\install.ps1 -Dump, start the game once, and configure again.")
    return()
endif()

add_library(neoai_sdk STATIC
    ${found_sdk}/SDK/Basic.cpp
    ${found_sdk}/SDK/CoreUObject_functions.cpp
    ${found_sdk}/SDK/Engine_functions.cpp
    ${found_sdk}/SDK/AIModule_functions.cpp
    ${found_sdk}/SDK/ReadyOrNot_functions.cpp
    ${found_sdk}/SDK/UMG_functions.cpp
    ${found_sdk}/SDK/NavigationSystem_functions.cpp)
target_include_directories(neoai_sdk SYSTEM PUBLIC ${found_sdk})
# Generated code: large translation units, and warnings nobody will act on.
target_compile_options(neoai_sdk PRIVATE /bigobj /W0 /MP)

add_library(NeoAI SHARED
    src/activities.cpp
    src/agents.cpp
    src/ambush.cpp
    src/body.cpp
    src/civilian.cpp
    src/config.cpp
    src/cover.cpp
    src/director.cpp
    src/doors.cpp
    src/events.cpp
    src/fire.cpp
    src/game.cpp
    src/hook.cpp
    src/kit.cpp
    src/lean.cpp
    src/lowready.cpp
    src/log.cpp
    src/main.cpp
    src/melee.cpp
    src/mind.cpp
    src/movement.cpp
    src/natives.cpp
    src/officers.cpp
    src/orders.cpp
    src/overlay.cpp
    src/parts.cpp
    src/perf.cpp
    src/placement.cpp
    src/resolve.cpp
    src/rooms.cpp
    src/search.cpp
    src/senses.cpp
    src/shotlog.cpp
    src/stage.cpp
    src/tactics.cpp
    src/targeting.cpp
    src/voice.cpp
    src/weapons.cpp
    src/wounds.cpp)
target_include_directories(NeoAI PRIVATE src)
target_compile_options(NeoAI PRIVATE /W3 /MP /bigobj)
target_compile_definitions(NeoAI PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(NeoAI PRIVATE neoai_sdk neoai_core minhook user32)
# Symbols beside each build (NeoAI.pdb), so a fault's "NeoAI.dll+offset" can be traced to a line.
target_compile_options(NeoAI PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(NeoAI PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
