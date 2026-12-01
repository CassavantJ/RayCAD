# kernel: the only OCCT wrapper. This is the ONLY CMakeLists that may name OpenCASCADE (PLAN.md 0.4 rule 1).
find_package(OpenCASCADE CONFIG REQUIRED)

# The toolkits ray_kernel calls into directly. Keep this list and occt_smoke.cpp in step: the smoke test
# fails if a toolkit listed here is not exercised, or (on Windows) if one is exercised but not listed.
set(RAY_OCCT_TOOLKITS
    TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim
    TKBO TKBool TKShHealing TKFillet TKOffset TKFeat TKMesh TKHLR
    TKXSBase TKDE TKDESTEP TKDEIGES TKDESTL TKLCAF TKXCAF)


add_library(ray_kernel STATIC
    kernel_module.cpp occt_smoke.cpp occt_smoke.h
    shape_impl.h shape.cpp shape_guard.cpp shape_check.cpp shape_serialize.cpp
    shape_testing.h shape_testing.cpp shape_testing_naming.cpp shape_testing_io.cpp
    query.cpp
    mesh.cpp mesh_testing.h include/ray_kernel/mesh_batch.h
    io_internal.h io_occt.h io_worker.cpp io_import.cpp io_export.cpp io_stl.cpp
    boolean_internal.h boolean_history.cpp boolean.cpp
    sweep_internal.h sweep_profile.cpp sweep.cpp sweep_path.cpp
    blend.cpp solid_ops.cpp profile_edges.cpp
    directedit_internal.h directedit_analysis.cpp directedit.cpp directedit_fault.cpp
    directedit_testing.h directedit_testing.cpp
    slice_internal.h slice_curves.cpp slice.cpp slice_corner.cpp
    include/ray_kernel/hlr.h hlr.cpp)
ray_module(ray_kernel DETERMINISTIC)
target_link_libraries(ray_kernel PRIVATE ray_core ${RAY_OCCT_TOOLKITS})
target_include_directories(ray_kernel SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
# Seam headers for other modules of src/ (not contracts, which are in include/ray): ray_kernel/mesh_batch.h (T-100),
# ray_kernel/hlr.h (the hidden-line projection of 2D drawings).
target_include_directories(ray_kernel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
list(JOIN RAY_OCCT_TOOLKITS "," _ray_occt_toolkits_csv)
target_compile_definitions(ray_kernel PRIVATE RAY_OCCT_TOOLKITS="${_ray_occt_toolkits_csv}")

if(MSVC)
    # Delay-load every OCCT DLL (spike S2: about 170 ms saved before main() on a first launch). The flags
    # are INTERFACE because /DELAYLOAD belongs to the link of the final executable, not of this archive.
    # A missing DLL now fails at first use, not at start-up; tests/unit/kernel covers every toolkit.
    foreach(_tk IN LISTS RAY_OCCT_TOOLKITS)
        target_link_options(ray_kernel INTERFACE "/DELAYLOAD:${_tk}.dll")
    endforeach()
    # LNK4199: an executable that calls into no OCCT toolkit yet gets "/DELAYLOAD ignored" for each one.
    target_link_options(ray_kernel INTERFACE "/IGNORE:4199")
    target_link_libraries(ray_kernel INTERFACE delayimp)
endif()
