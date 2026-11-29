# The headless executable for tests and golden files. It depends on api only: no Qt, no window.
add_executable(raycad-cli main.cpp)
target_link_libraries(raycad-cli PRIVATE ray_api)
set_property(TARGET raycad-cli PROPERTY FOLDER "apps")
ray_version_resource(raycad-cli FILE_NAME raycad-cli.exe DESCRIPTION "RayCAD command line")
