# PLAN.md section 9 measurements that need the application's window (task T-100). They print "[perf]" lines and
# assert no budget: docs/reports/performance.md judges them. They are not CTest tests (no tier runs them):
# tools/perf_pass.py runs the executable directly, one case per process, with RAY_TEST_SCREEN set and vsync on (the
# hover latency is what a user sees on a real display).
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick Test)

add_executable(ray_bench_ui ui_bench_test.cpp)
target_link_libraries(ray_bench_ui PRIVATE ray_ui ray_render ray_api Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
                                           Catch2::Catch2)
target_include_directories(ray_bench_ui PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(ray_bench_ui PRIVATE
    RAY_KERNEL_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/unit/kernel/data"
    RAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_property(TARGET ray_bench_ui PROPERTY FOLDER "tests")
if(WIN32)
    target_link_libraries(ray_bench_ui PRIVATE psapi)
endif()
