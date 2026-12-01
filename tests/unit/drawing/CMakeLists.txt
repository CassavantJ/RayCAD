# drawing unit tests (2D drawings, feature-gaps.md 2.4): the model's frames and scales, storage and the drawing.*
# commands with undo, the hidden-line projection, the sheet, sections and details, dimensions and annotations (through
# a real document with a hole feature), and the DXF goldens
# (tests/golden/drawing; RAYCAD_GOLDEN_PRODUCED and tools/update_golden.py --suite drawing update it).
add_executable(ray_drawing_tests drawing_test.cpp annotation_test.cpp)
target_link_libraries(ray_drawing_tests PRIVATE ray_api ray_doc ray_drawing ray_kernel ray_naming ray_core
    Catch2::Catch2WithMain)
target_include_directories(ray_drawing_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests/unit/core_jobs")
target_compile_definitions(ray_drawing_tests PRIVATE RAY_GOLDEN_DRAWING_DIR="${CMAKE_SOURCE_DIR}/tests/golden/drawing")
ray_add_test(ray_drawing_tests)
set_tests_properties(ray_drawing_tests PROPERTIES LABELS "quick")