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

# The window tests: Catch2 driving the real window with the real session (drawing_window.h has what they share), one
# executable each so that every one stays well under the CTest timeout.
#   ray_ui_drawing_tests         drawing_view_test.cpp, as above
#   ray_ui_drawing_tools_tests   drawing_tools_test.cpp: the angle, ordinate, baseline, chain, radius, surface finish,
#                                datum, feature control frame, centre mark and centre line tools placed with the mouse;
#                                tolerances, prefix, suffix and the value override edited in the dimension's panel
#   ray_ui_drawing_sheets_tests  drawing_sheets_test.cpp: a section's cutting line freed with Ctrl, a detail's centre
#                                grip, a view with its sections and details moved to another sheet, the sheet panel's
#                                controls (a custom sheet turned), the DXF export menu, the title block's template list
#                                and its "this sheet only" switch, and print (the PDF it would open, no viewer opened)
#   ray_ui_drawing_views_tests   drawing_views_test.cpp: an auxiliary view placed with the mouse on an inclined edge
#                                (true size, aligned square to the edge), slid along its normal, following its parent
#                                and the model; a long bar's front view broken with the break tool, a dimension across
#                                the break (the model's length), its break line's grip, PDF and DXF exports
#   ray_ui_drawing_template_tests drawing_template_test.cpp: the title block template editor (cells added, moved and
#                                resized by mouse, a wrapping field, a logo, undo, saved to a library and used in
#                                another drawing; the PDF's image object and the DXF's IMAGE), and a metric document
#                                end to end (its template, ISO style, dimensions in mm, exports)
#   ray_ui_drawing_review_tests  drawing_review_test.cpp: a drawing dimension's repaired reference confirmed in the
#                                reference review panel by mouse, then re-picked
function(ray_drawing_window_test name source)
    add_executable(${name} ${source} drawing_window.h)
    target_link_libraries(${name} PRIVATE ray_ui ray_render ray_api Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
                                          Catch2::Catch2)
    target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
    target_compile_definitions(${name} PRIVATE RAY_SHOTS_DIR="${CMAKE_SOURCE_DIR}/build/shots") # drawing_*.png
    set_property(TARGET ${name} PROPERTY FOLDER "tests")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 4)
    ray_test_runtime_path(${name} QT)
    get_test_property(${name} ENVIRONMENT_MODIFICATION _mods)
    if(NOT _mods)
        set(_mods)
    endif()
    list(APPEND _mods "QSG_NO_VSYNC=set:1")
    set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "${_mods}")
endfunction()
ray_drawing_window_test(ray_ui_drawing_tests drawing_view_test.cpp)
ray_drawing_window_test(ray_ui_drawing_tools_tests drawing_tools_test.cpp)
ray_drawing_window_test(ray_ui_drawing_sheets_tests drawing_sheets_test.cpp)
ray_drawing_window_test(ray_ui_drawing_views_tests drawing_views_test.cpp)
ray_drawing_window_test(ray_ui_drawing_template_tests drawing_template_test.cpp)
target_link_libraries(ray_ui_drawing_template_tests PRIVATE ray_sketch) # the DXF read back (ray_sketch/dxf_reader.h)
ray_drawing_window_test(ray_ui_drawing_review_tests drawing_review_test.cpp)
target_link_libraries(ray_ui_drawing_review_tests PRIVATE ray_kernel ray_naming) # the edge picked, found in the model
