# drawing: 2D drawings (feature-gaps.md 2.4): the drawing data model, view lines by hidden-line projection, the sheet
# as vector graphics and its DXF. Allowed dependencies: PLAN.md section 1.1. PDF and print are drawn in src/ui.
add_library(ray_drawing STATIC
    include/ray_drawing/model.h
    include/ray_drawing/views.h
    include/ray_drawing/sheet.h
    include/ray_drawing/output.h
    model.cpp
    views.cpp
    sheet.cpp
    output.cpp)
ray_module(ray_drawing)
target_link_libraries(ray_drawing PRIVATE ray_core ray_sketch)
# ray_drawing/views.h shows the kernel's hidden-line types (ray_kernel/hlr.h), so the kernel is PUBLIC.
target_link_libraries(ray_drawing PUBLIC ray_kernel)
target_include_directories(ray_drawing PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")