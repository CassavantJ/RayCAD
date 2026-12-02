# api unit tests (task T-017): the action registry, the app session, the headless app and crash recovery.

# The process the recovery tests kill (api_helper.cpp); the CLI recovery test uses it too.
add_executable(ray_api_helper api_helper.cpp)
target_link_libraries(ray_api_helper PRIVATE ray_api)
set_property(TARGET ray_api_helper PROPERTY FOLDER "tests")

add_executable(ray_api_tests
    actions_test.cpp
    cam_app_test.cpp
    cancel_commit_test.cpp
    external_app_test.cpp
    features_test.cpp
    hole_actions_test.cpp
    last_good_test.cpp # the last good values of broken dimensions, folded into the step that broke them
    measure_test.cpp
    project_into_test.cpp # feature gap A4: projecting into a sketch earlier in the history
    recovery_test.cpp
    references_test.cpp # T-083: the reference review's listing and commands
    replace_import_test.cpp # T-084: replacing an imported part with a new revision
    session_test.cpp
    settings_test.cpp
    verify_post_test.cpp # feature B14: the posted program's cutter compensation
    # Temp folders with non-ASCII names and child processes, shared with the store tests.
    "${CMAKE_SOURCE_DIR}/tests/unit/store/store_test_util.cpp"
)
# The tests reach the document, store and kernel types through <ray/api.h>; they link what the api links.
target_link_libraries(ray_api_tests PRIVATE ray_api ray_store ray_doc ray_kernel ray_core Catch2::Catch2WithMain)
# schema.h and json.h are private to src/api; test_dispatcher.h is the UI-thread double of the job tests;
# store_test_util.h and the store's private lock.h serve the process helpers.
target_include_directories(ray_api_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/api" "${CMAKE_SOURCE_DIR}/tests/unit/core_jobs"
    "${CMAKE_SOURCE_DIR}/tests/unit/store" "${CMAKE_SOURCE_DIR}/src/store"
    # The measure tests (T-022) build reference parts with the kernel's test builders (shape_testing.h, no OCCT header).
    "${CMAKE_SOURCE_DIR}/src/kernel")
target_compile_definitions(ray_api_tests PRIVATE RAY_KERNEL_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/unit/kernel/data"
    RAY_CORPUS_DIR="${CMAKE_SOURCE_DIR}/tests/corpus/files" RAY_STORE_HELPER="$<TARGET_FILE:ray_api_helper>"
    # The built-in library as the build copies it beside the programs (src/api/CMakeLists.txt), for the post list.
    RAY_BUILTIN_LIBRARY_COPY="$<TARGET_FILE_DIR:ray_api_tests>/resources/library")
add_dependencies(ray_api_tests ray_api_helper)
set_property(TARGET ray_api_tests PROPERTY FOLDER "tests")
# Eight CTest entries, by source file (Catch2's -# makes every file a tag, "[#session_test]"), so that each stays well
# under the 300 s timeout on a fully busy machine: the whole suite took 19 s alone and 218 to 339 s beside a 32-thread
# burner, the time spent waiting for processors at thread hand-offs, not in work (T-080 round 9). The last entry takes
# every file the others do not name, so a new file runs without being listed here.
set(_api_named "[#session_test]" "[#recovery_test]" "[#cam_app_test]" "[#replace_import_test]" "[#actions_test]"
    "[#features_test]" "[#hole_actions_test]")
string(REPLACE ";" "~" _api_rest "~${_api_named}")
foreach(_entry IN ITEMS
        "session|[#session_test]~[session-b]"
        "session_b|[#session_test][session-b]"
        "recovery|[#recovery_test]"
        "cam|[#cam_app_test]"
        "replace_import|[#replace_import_test]"
        "actions|[#actions_test],[#hole_actions_test]"
        "features|[#features_test]"
        "rest|${_api_rest}")
    string(REPLACE "|" ";" _pair "${_entry}")
    list(GET _pair 0 _name)
    list(GET _pair 1 _spec)
    add_test(NAME ray_api_tests_${_name} COMMAND ray_api_tests "-#" "${_spec}")
    ray_test_runtime_path(ray_api_tests_${_name})
endforeach()
