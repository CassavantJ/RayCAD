# 2D drawings in the UI (feature-gaps.md 2.4; src/ui/drawing).
#   ray_ui_drawing_pdf_tests  no window: the block with a hole's A3 sheet as PDF (one page of the sheet's size, the
#                             golden tests/golden/drawing/block_hole_a3.pdf.txt: the page's content decompressed, text
#                             objects left out; RAYCAD_GOLDEN_PRODUCED and tools/update_golden.py --suite drawing update
#                             it), and the sheet painted on an image.
#   ray_ui_drawing_tests      Catch2 driving the real window with the real session: a part, New Drawing from Part,
#                             the views made, a view dragged, undo, a model change, PDF and DXF exports, close; and
#                             dimensions and annotations placed with the mouse (snapped, previewed), dragged, undone,
#                             re-attached, following a model change, broken by a deleted hole, exported; the title
#                             block's panel (fields, revisions, templates, saving one to a library folder).
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick Test)

add_executable(ray_ui_drawing_pdf_tests drawing_pdf_test.cpp)
target_link_libraries(ray_ui_drawing_pdf_tests PRIVATE ray_ui ray_api ray_doc ray_drawing ray_kernel ray_naming ray_core
                                                       Qt6::Core Qt6::Gui Catch2::Catch2)
target_include_directories(ray_ui_drawing_pdf_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(ray_ui_drawing_pdf_tests PRIVATE
                           RAY_GOLDEN_DRAWING_DIR="${CMAKE_SOURCE_DIR}/tests/golden/drawing")
set_property(TARGET ray_ui_drawing_pdf_tests PROPERTY FOLDER "tests")
add_test(NAME ray_ui_drawing_pdf_tests COMMAND ray_ui_drawing_pdf_tests)
set_tests_properties(ray_ui_drawing_pdf_tests PROPERTIES TIMEOUT 300)
ray_test_runtime_path(ray_ui_drawing_pdf_tests QT)

add_executable(ray_ui_drawing_tests drawing_view_test.cpp)
target_link_libraries(ray_ui_drawing_tests PRIVATE ray_ui ray_render ray_api Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick
                                                   Qt6::Test Catch2::Catch2)
target_include_directories(ray_ui_drawing_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(ray_ui_drawing_tests PRIVATE RAY_SHOTS_DIR="${CMAKE_SOURCE_DIR}/build/shots") # drawing_*.png
set_property(TARGET ray_ui_drawing_tests PROPERTY FOLDER "tests")
add_test(NAME ray_ui_drawing_tests COMMAND ray_ui_drawing_tests)
set_tests_properties(ray_ui_drawing_tests PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 4)
ray_test_runtime_path(ray_ui_drawing_tests QT)
get_test_property(ray_ui_drawing_tests ENVIRONMENT_MODIFICATION _mods)
if(NOT _mods)
    set(_mods)
endif()
list(APPEND _mods "QSG_NO_VSYNC=set:1")
set_tests_properties(ray_ui_drawing_tests PROPERTIES ENVIRONMENT_MODIFICATION "${_mods}")
