# Post host tests (task T-039): number formatting, the writer, the host's motion services, the QuickJS-NG sandbox and
# its limits, the two test posts (posts/) with their goldens (tests/golden/gcode/host), and the 1 M-move bench.
add_executable(ray_post_tests
    post_test_util.h
    format_test.cpp
    writer_test.cpp
    motion_test.cpp
    sandbox_test.cpp
    engine_test.cpp
    host_additions_test.cpp
    shipped_posts_test.cpp
    parts_test.cpp # several parts per setup (gap 6): offset changes and patterns in every shipped post
    empty_section_test.cpp # a toolpath without moves (an empty rest operation): left out of every shipped post
    bench_test.cpp
    setupsheet_test.cpp) # T-076: the setup sheet's HTML and its goldens (tests/golden/setupsheet)
# ray_cam for Toolpath::deserialize: the shipped-post matrix (T-040, T-041) posts the drilling operation's golden
# toolpaths (tests/golden/toolpaths).
target_link_libraries(ray_post_tests PRIVATE ray_post ray_cam ray_core Catch2::Catch2WithMain)
# Feature B14 item 2: the subprogram test reads its programs back with the product's G-code reader (src/gcode). The
# round trip of the goldens keeps its own, independent reader (roundtrip/).
target_link_libraries(ray_post_tests PRIVATE ray_gcode)
# The private headers of src/post (engine.h, engine_motion.h, writer.h, format.h); none includes quickjs.h.
target_include_directories(ray_post_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/post")
target_compile_definitions(ray_post_tests PRIVATE
    RAY_POST_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    RAY_GOLDEN_GCODE_DIR="${CMAKE_SOURCE_DIR}/tests/golden/gcode/host"
    RAY_GOLDEN_GCODE_ROOT="${CMAKE_SOURCE_DIR}/tests/golden/gcode"
    RAY_TOOLPATH_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden/toolpaths"
    RAY_SHIPPED_POSTS_DIR="${CMAKE_SOURCE_DIR}/resources/library/posts"
    RAY_GOLDEN_SETUPSHEET_DIR="${CMAKE_SOURCE_DIR}/tests/golden/setupsheet")
if(RAY_SANITIZE)
    target_compile_definitions(ray_post_tests PRIVATE RAY_SANITIZED_BUILD)
endif()
set_property(TARGET ray_post_tests PROPERTY FOLDER "tests")
# The bench ([bench][wallclock]) runs alone as ray_post_tests_wallclock (tests/tiers.cmake).
add_test(NAME ray_post_tests COMMAND ray_post_tests "~[wallclock]")
ray_test_runtime_path(ray_post_tests)

# File output (task T-047, src/post/output*): names, overwrite rules, atomic writes on a local folder, a loopback SMB
# share when there is one ([smb] skips otherwise), a file-system fake, and a helper process killed mid-write.
add_executable(ray_post_output_helper output_helper.cpp)
target_link_libraries(ray_post_output_helper PRIVATE ray_post ray_core)
target_include_directories(ray_post_output_helper PRIVATE "${CMAKE_SOURCE_DIR}/src/post")
set_property(TARGET ray_post_output_helper PROPERTY FOLDER "tests")
add_executable(ray_post_output_tests output_test.cpp)
target_link_libraries(ray_post_output_tests PRIVATE ray_post ray_cam ray_core Catch2::Catch2WithMain)
target_include_directories(ray_post_output_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/post")
target_compile_definitions(ray_post_output_tests PRIVATE
    RAY_POST_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    RAY_GOLDEN_GCODE_ROOT="${CMAKE_SOURCE_DIR}/tests/golden/gcode"
    RAY_POST_OUTPUT_HELPER="$<TARGET_FILE:ray_post_output_helper>")
add_dependencies(ray_post_output_tests ray_post_output_helper)
set_property(TARGET ray_post_output_tests PROPERTY FOLDER "tests")
add_test(NAME ray_post_output_tests COMMAND ray_post_output_tests)
ray_test_runtime_path(ray_post_output_tests)

add_subdirectory(roundtrip) # T-043: the independent G-code interpreter and the round trip of the goldens
