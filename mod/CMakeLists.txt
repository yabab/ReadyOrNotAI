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

# The game's names ignore case, and a session keeps whichever spelling reached the engine first
# ("Door" in one, "door" in another: core/include/neoai/names.h). The SDK looks classes and
# functions up by exact spelling, so the source that does the looking is built from a copy that
# does not.
set(sdk_search ${found_sdk}/SDK/CoreUObject_functions.cpp)
set(sdk_search_fixed ${CMAKE_CURRENT_BINARY_DIR}/sdk/CoreUObject_functions.cpp)
file(READ ${sdk_search} sdk_text)
function(neoai_respell old new)
    string(FIND "${sdk_text}" "${old}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "The SDK's name search is not as expected: no '${old}' in ${sdk_search}")
    endif()
    string(REPLACE "${old}" "${new}" sdk_text "${sdk_text}")
    set(sdk_text "${sdk_text}" PARENT_SCOPE)
endfunction()
neoai_respell("#include \"Basic.hpp\"" "#include \"Basic.hpp\"\n#include <neoai/names.h>")
neoai_respell("Object->GetName() == Name" "neoai::names::Is(Object->GetName(), Name)")
neoai_respell("Object->GetFullName() == FullName" "neoai::names::Is(Object->GetFullName(), FullName)")
neoai_respell("Clss->GetName() != ClassName" "!neoai::names::Is(Clss->GetName(), ClassName)")
neoai_respell("Field->GetName() == FuncName" "neoai::names::Is(Field->GetName(), FuncName)")
set(sdk_written "")
if(EXISTS ${sdk_search_fixed})
    file(READ ${sdk_search_fixed} sdk_written)
endif()
if(NOT sdk_written STREQUAL sdk_text)
    file(WRITE ${sdk_search_fixed} "${sdk_text}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sdk_search})

add_library(neoai_sdk STATIC
    ${found_sdk}/SDK/Basic.cpp
    ${sdk_search_fixed}
    ${found_sdk}/SDK/Engine_functions.cpp
    ${found_sdk}/SDK/AIModule_functions.cpp
    ${found_sdk}/SDK/ReadyOrNot_functions.cpp
    ${found_sdk}/SDK/FMODStudio_functions.cpp
    ${found_sdk}/SDK/UMG_functions.cpp
    ${found_sdk}/SDK/NavigationSystem_functions.cpp)
target_include_directories(neoai_sdk SYSTEM PUBLIC ${found_sdk})
target_include_directories(neoai_sdk PRIVATE ${found_sdk}/SDK ${CMAKE_SOURCE_DIR}/core/include)
# Generated code: large translation units, and warnings nobody will act on.
target_compile_options(neoai_sdk PRIVATE /bigobj /W0 /MP)

add_library(NeoAI SHARED
    src/activities.cpp
    src/agents.cpp
    src/aimless.cpp
    src/ambush.cpp
    src/ammotypes.cpp
    src/body.cpp
    src/breachthrow.cpp
    src/charge.cpp
    src/civilian.cpp
    src/config.cpp
    src/cover.cpp
    src/crouch.cpp
    src/director.cpp
    src/doorforce.cpp
    src/doorleaf.cpp
    src/doorpull.cpp
    src/doors.cpp
    src/duel.cpp
    src/events.cpp
    src/fire.cpp
    src/game.cpp
    src/halfup.cpp
    src/handover.cpp
    src/hiding.cpp
    src/hook.cpp
    src/hunt.cpp
    src/identity.cpp
    src/kit.cpp
    src/lean.cpp
    src/lights.cpp
    src/lowready.cpp
    src/log.cpp
    src/main.cpp
    src/melee.cpp
    src/mind.cpp
    src/mission.cpp
    src/movement.cpp
    src/music.cpp
    src/natives.cpp
    src/officers.cpp
    src/orders.cpp
    src/overlay.cpp
    src/parity.cpp
    src/parts.cpp
    src/perf.cpp
    src/placement.cpp
    src/pose.cpp
    src/resolve.cpp
    src/roe.cpp
    src/routes.cpp
    src/rooms.cpp
    src/search.cpp
    src/senses.cpp
    src/shotlog.cpp
    src/stage.cpp
    src/tactics.cpp
    src/targeting.cpp
    src/traps.cpp
    src/vip.cpp
    src/voice.cpp
    src/unseen.cpp
    src/walls.cpp
    src/weapons.cpp
    src/wounds.cpp)
target_include_directories(NeoAI PRIVATE src)
target_compile_options(NeoAI PRIVATE /W3 /MP /bigobj)
target_compile_definitions(NeoAI PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(NeoAI PRIVATE neoai_sdk neoai_core minhook user32)
# Symbols beside each build (NeoAI.pdb), so a fault's "NeoAI.dll+offset" can be traced to a line.
target_compile_options(NeoAI PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(NeoAI PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>
    $<$<CONFIG:Release>:/PDBALTPATH:%_PDB%>)  # no folder of the build PC in the DLL
