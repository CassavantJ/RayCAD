# PLAN.md section 9 measurements that nothing else measured, without a window (task T-100). They print "[perf]" lines
# and assert no budget: docs/reports/performance.md judges them. They are not CTest tests (no tier runs them):
# tools/perf_pass.py runs the executable directly, one case per process.
add_executable(ray_bench_perf perf_bench_test.cpp)
target_link_libraries(ray_bench_perf PRIVATE ray_api ray_store ray_doc ray_cam ray_sim ray_post ray_naming ray_render
                                             ray_sketch ray_kernel ray_lib ray_core Catch2::Catch2WithMain)
# The offscreen viewport's test helpers (tests/unit/render), the sketch grids (tests/unit/sketch) and the kernel's
# shape builders (src/kernel/shape_testing.h).
target_include_directories(ray_bench_perf PRIVATE "${CMAKE_SOURCE_DIR}/tests/unit/render"
                                                  "${CMAKE_SOURCE_DIR}/tests/unit/sketch" "${CMAKE_SOURCE_DIR}/src/render"
                                                  "${CMAKE_SOURCE_DIR}/src/kernel" "${CMAKE_SOURCE_DIR}/src/sketch")
target_compile_definitions(ray_bench_perf PRIVATE
    RAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    RAY_THEMES_DIR="${CMAKE_SOURCE_DIR}/resources/themes"
    RAY_THEME_SCHEMA="${CMAKE_SOURCE_DIR}/schemas/theme.schema.json")
set_property(TARGET ray_bench_perf PROPERTY FOLDER "tests")
if(WIN32)
    target_link_libraries(ray_bench_perf PRIVATE psapi)
endif()
