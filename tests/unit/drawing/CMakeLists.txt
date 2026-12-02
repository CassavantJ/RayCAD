# drawing unit tests (2D drawings, feature-gaps.md 2.4): the model's frames and scales, storage and the drawing.*
# commands with undo, the hidden-line projection, the sheet, sections and details, dimensions and annotations (through
# a real document with a hole feature), and the DXF goldens
# (tests/golden/drawing; RAYCAD_GOLDEN_PRODUCED and tools/update_golden.py --suite drawing update it).
# annotation_refs_test.cpp: Split, Merged and confirmed or unconfirmed Repaired references of annotations;
# asme_drawing_test.cpp: one whole ASME inch drawing (tapped and counterbored holes) and its DXF golden.
# dimension_test.cpp: a broken dimension's last good value, decimals per dimension, the dimension line dragged apart
# from its text, text placed clear of the views and other dimensions, and how values are written.
# section_dims_test.cpp: dimensions on a section view's cut lines and vertices, following the model, Broken when the
# face a line was cut from is gone.
# auxiliary_test.cpp: auxiliary views: the frame (true length of an inclined face), the alignment along the edge's
# normal under a drag and a parent's move, the arrow and label, the edge following the model and kept when it breaks.
# broken_view_test.cpp: broken views: the view-to-sheet mapping, nothing drawn in the gap, a dimension across a break
# measuring the model (its DXF length factor too), picks and text positions through it, the DXF golden
# broken_bar_a3.dxf, storage.
# titleblock_logo_test.cpp: title block pictures (a PNG made in code: test_png.h) and wrapping cells: their JSON form
# and strict checks, wrapText, composed cells and notes, the picture in DXF (IMAGE, IMAGEDEF and the objects they
# need, read back with RayCAD's own reader) and the file beside it, the template command's keepSheets.
# dxf_dimension_check.h: a sheet's DXF with DIMENSION entities read back with RayCAD's own DXF reader
# (ray_sketch/dxf_reader.h) and checked (annotation_test.cpp, asme_drawing_test.cpp), with their goldens
# block_dims_a3_dimension.dxf and asme_inch_ansi_b_dimension.dxf.
add_executable(ray_drawing_tests drawing_test.cpp annotation_test.cpp titleblock_test.cpp annotation_refs_test.cpp
                                 asme_drawing_test.cpp dimension_test.cpp section_dims_test.cpp auxiliary_test.cpp
                                 broken_view_test.cpp titleblock_logo_test.cpp
                                 dxf_dimension_check.h test_png.h)
target_link_libraries(ray_drawing_tests PRIVATE ray_api ray_doc ray_drawing ray_sketch ray_kernel ray_naming ray_core
    Catch2::Catch2WithMain)
target_include_directories(ray_drawing_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests/unit/core_jobs")
# Title block templates (titleblock_test.cpp): a DXF golden per shipped template, and the shipped template files.
target_compile_definitions(ray_drawing_tests PRIVATE RAY_GOLDEN_DRAWING_DIR="${CMAKE_SOURCE_DIR}/tests/golden/drawing"
                                                     RAY_LIBRARY_DIR="${CMAKE_SOURCE_DIR}/resources/library")
ray_add_test(ray_drawing_tests)
set_tests_properties(ray_drawing_tests PROPERTIES LABELS "quick")