# sketch: Sketch entities, constraints, solver, DXF. Allowed dependencies: PLAN.md section 1.1.
add_library(ray_sketch STATIC
    sketch_module.cpp
    model.h model.cpp
    solver_internal.h solver_system.h solver.cpp
    solver_translate.h solver_translate.cpp
    solver_iterate.h solver_iterate.cpp
    solver_diagnose.h solver_diagnose.cpp
    solver_drag.h solver_drag.cpp
    loops.h loops.cpp loops_curves.h loops_curves.cpp
    infer.cpp
    dxf.h dxf_read.cpp dxf_write.cpp
    include/ray_sketch/dxf_writer.h include/ray_sketch/dxf_reader.h)
ray_module(ray_sketch DETERMINISTIC)
# Seam headers for other modules of src/: ray_sketch/dxf_writer.h, the DXF writer 2D drawings write their sheets with;
# ray_sketch/dxf_reader.h, what the DXF reader finds besides geometry (DIMENSION entities, handles, blocks, styles),
# which the drawing tests read the drawings' DXF back with.
target_include_directories(ray_sketch PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ray_sketch PRIVATE ray_core ray_kernel)

# PlaneGCS (FreeCAD 1.1.4, LGPL-2.1-or-later), vendored unmodified with a small shim; see third_party/planegcs.
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/planegcs" "${PROJECT_BINARY_DIR}/third_party/planegcs")
target_link_libraries(ray_sketch PRIVATE ray_planegcs)
