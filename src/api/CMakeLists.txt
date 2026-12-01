# api: Action registry, app session, headless app. Allowed dependencies: PLAN.md section 1.1.
add_library(ray_api STATIC
    api_module.cpp
    include/ray_api/viewer.h
    include/ray_api/recent_files.h
    include/ray_api/settings.h
    settings.cpp
    include/ray_api/measure.h
    include/ray_api/sketch_edit.h
    sketch_edit.cpp
    include/ray_api/feature_edit.h
    feature_edit.cpp
    include/ray_api/cam_setup.h # the CAM workspace's setup preview and helpers (T-044)
    cam_setup.cpp
    include/ray_api/cam_operation.h # the operation panel's types, feeds, holes and backplot (T-045)
    cam_operation.cpp
    include/ray_api/cam_post.h # posting, the gate and file output (T-047)
    cam_post.cpp
    cam_post_actions.h
    cam_post_actions.cpp
    include/ray_api/cam_tools.h # the tool library manager's item formats and checked saves (T-046)
    cam_tools.cpp
    cam_template_actions.h # operation templates: the cam.template.* actions and cam.batch (T-057)
    cam_template_actions.cpp
    include/ray_api/cam_cycletime.h # the cycle-time estimate per setup and operation (T-059)
    cam_cycletime.cpp
    include/ray_api/cam_setupsheet.h # setup sheets: the gate, the HTML, file names and output (T-076)
    cam_setupsheet.cpp
    include/ray_api/cam_sim.h # the SimProgram of a setup, and the simulator that carries stock between setups (T-075)
    include/ray_api/cam_control_motion.h # feature B14: cutter compensation and rapids as the control runs them
    cam_control_motion.cpp
    cam_sim.cpp
    include/ray_api/cam_sim_session.h # the on-screen simulation of a setup: timeline, seeks, display meshes (T-074)
    cam_sim_session.cpp
    include/ray_api/cam_fixtures.h # a library vise placed on a setup's stock (the fixtures panel, after T-077)
    cam_fixtures.cpp
    include/ray_api/cam_clipboard.h # duplicate, copy and paste of operations and setups (gap 5)
    cam_clipboard.cpp
    include/ray_api/cam_parts.h # a setup's program laid out over several parts (gap 6)
    cam_parts.cpp
    include/ray_api/cam_sketch.h # machining sketch curves: the CAM snapshot with sketches (gap B7)
    cam_sketch.cpp
    include/ray_api/cam_sort.h # sorting a setup's operations by tool, and the advice while it would help (gap B6)
    cam_sort.cpp
    include/ray_api/cam_trim.h # toolpath trimming: passes, the edits of a pick or a region, the trim command (gap B16)
    cam_trim.cpp
    include/ray_api/references.h # every reference of a document and how it resolves, for the reference review (T-083)
    references.cpp
    include/ray_api/nc_program.h # an outside NC program read for the backplot (feature gap 9)
    include/ray_api/drawing.h # 2D drawings: a new drawing from the part, view geometry, sheets, DXF, dimensions
    drawing.cpp
    drawing_annotations.cpp
    last_good.cpp # the last good values of broken dimensions, folded into the step that broke them
    nc_program.cpp
    include/ray_api/cam_verify_post.h # feature B14: the posted program read back, compared and simulated
    cam_verify_post.cpp
    include/ray_api/replace_import.h # replacing an imported part with a new revision of its file (T-084)
    replace_import_actions.h
    replace_import.cpp
    viewer.cpp
    measure.cpp
    measure_actions.h
    measure_actions.cpp
    app.cpp
    builtin_actions.cpp
    cam_wiring.cpp     # operation registry, CAM engine, library stack and post engine of the app
    describe.cpp
    files.cpp
    program_dir.cpp
    json.cpp
    recovery.cpp
    registry.cpp
    schema.cpp
    search.cpp
    ui_thread.cpp
)
ray_module(ray_api)
# ray_api/viewer.h: what the desktop viewer (src/ui) needs from kernel and naming, without Qt (task T-020).
target_include_directories(ray_api PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ray_api PRIVATE ray_core ray_kernel ray_naming ray_sketch ray_lib ray_doc ray_store ray_cam ray_sim ray_post)
# Feature gap 9: ray_api/nc_program.h shows the reader's types (ray_gcode/reader.h) to src/ui, so it is PUBLIC.
target_link_libraries(ray_api PUBLIC ray_gcode)
# 2D drawings: ray_api/drawing.h shows the drawing module's types (ray_drawing/*.h) to src/ui, so it is PUBLIC.
target_link_libraries(ray_api PUBLIC ray_drawing)

# The built-in library (resources/library) beside the programs, where the app looks for it (api.h
# AppOptions::builtinLibraryDir): <bin>/resources/library in the build tree, as an installed Windows program has it.
# Every executable of the build (the apps and the tests) is in that folder. Copied again when a file changes.
file(GLOB_RECURSE RAY_BUILTIN_LIBRARY_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/library/*")
get_property(_ray_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_ray_multi_config)
    set(_ray_bin "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_ray_bin "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()
set(_ray_library_stamp "${CMAKE_CURRENT_BINARY_DIR}/builtin_library_$<CONFIG>.stamp")
add_custom_command(OUTPUT "${_ray_library_stamp}"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_ray_bin}/resources/library"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_SOURCE_DIR}/resources/library" "${_ray_bin}/resources/library"
    COMMAND "${CMAKE_COMMAND}" -E touch "${_ray_library_stamp}"
    DEPENDS ${RAY_BUILTIN_LIBRARY_FILES}
    COMMENT "Copying the built-in library beside the programs"
    VERBATIM)
add_custom_target(ray_builtin_library DEPENDS "${_ray_library_stamp}")
set_property(TARGET ray_builtin_library PROPERTY FOLDER "resources")
add_dependencies(ray_api ray_builtin_library)
