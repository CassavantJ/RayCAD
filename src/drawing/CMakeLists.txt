# drawing: 2D drawings (feature-gaps.md 2.4): the drawing data model, view lines by hidden-line projection, dimensions
# and annotations, title block templates as data (titleblock.h, with a small JSON reader of its own: tjson.h), the sheet
# as vector graphics and its DXF. Allowed dependencies: PLAN.md section 1.1. PDF and print
# are drawn in src/ui.
add_library(ray_drawing STATIC
    include/ray_drawing/model.h
    include/ray_drawing/views.h
    include/ray_drawing/sheet.h
    include/ray_drawing/output.h
    include/ray_drawing/annotations.h
    include/ray_drawing/titleblock.h
    annotate.h
    dimgeom.h
    tjson.h
    model.cpp
    titleblock.cpp
    tjson.cpp
    annotations.cpp
    annotate.cpp
    dimgeom.cpp
    views.cpp
    sheet.cpp
    output.cpp)
ray_module(ray_drawing)
target_link_libraries(ray_drawing PRIVATE ray_core ray_sketch)
# ray_drawing/views.h shows the kernel's hidden-line types (ray_kernel/hlr.h), and model.h the persistent names of
# annotations' references (naming::TopoRef), so the kernel and naming are PUBLIC.
target_link_libraries(ray_drawing PUBLIC ray_kernel ray_naming)
target_include_directories(ray_drawing PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")