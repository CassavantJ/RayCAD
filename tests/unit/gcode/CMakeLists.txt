# gcode unit tests (feature gap 9): the product's G-code reader, src/gcode. A table of small programs and the moves,
# issues and summary each must give.
add_executable(ray_gcode_tests reader_test.cpp)
target_link_libraries(ray_gcode_tests PRIVATE ray_gcode ray_core Catch2::Catch2WithMain)
ray_add_test(ray_gcode_tests)
