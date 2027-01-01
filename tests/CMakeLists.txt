set(NEOAI_TEST_GROUPS accuracy perception memory state decisions tuning handling body volley melee orders tactics penetration maneuver movement civilian resolve hiding wounds following ambush door names records ammo roe stacking character engage lights hunt hearing walls aimless throwing charge)

set(NEOAI_TEST_SOURCES main.cpp)
foreach(group IN LISTS NEOAI_TEST_GROUPS)
    list(APPEND NEOAI_TEST_SOURCES test_${group}.cpp)
endforeach()

add_executable(neoai_tests ${NEOAI_TEST_SOURCES})
target_link_libraries(neoai_tests PRIVATE neoai_core)
# The tuning tests read the settings as they ship.
target_compile_definitions(neoai_tests PRIVATE NEOAI_INI="${CMAKE_SOURCE_DIR}/mod/NeoAI.ini")
if(MSVC)
    target_compile_options(neoai_tests PRIVATE /W4 /permissive- /utf-8)
endif()

foreach(group IN LISTS NEOAI_TEST_GROUPS)
    add_test(NAME neoai.${group} COMMAND neoai_tests ${group})
endforeach()
