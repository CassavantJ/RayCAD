# gcode: the product's G-code reader (feature gap 9): an outside NC program read into motions for the backplot.
# Allowed dependencies: PLAN.md section 1.1. Kept apart from the test-only reader of tests/unit/post/roundtrip.
add_library(ray_gcode STATIC
    include/ray_gcode/reader.h
    reader.cpp)
ray_module(ray_gcode DETERMINISTIC)
target_link_libraries(ray_gcode PRIVATE ray_core)
target_include_directories(ray_gcode PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
