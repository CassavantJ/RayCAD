# Windows version resource for a RayCAD program: what Explorer shows under Properties, Details, and what code
# signing (docs/release/code-signing-policy.md) and the package checks (packaging/windows/stage.py) read. The
# version has one source, project(RayCAD VERSION ...) in the top-level CMakeLists.txt; nothing here repeats it.
#
#   ray_version_resource(<target> FILE_NAME <raycad.exe> DESCRIPTION <text>)
#
# Elsewhere than Windows it does nothing.
if(WIN32)
    enable_language(RC)
endif()

set(RAY_VERSION_COMPANY "RayCAD project")
set(RAY_VERSION_PRODUCT "RayCAD")
set(RAY_VERSION_COPYRIGHT "RayCAD project. Free software under the GNU LGPL, version 2.1 or later.")

function(ray_version_resource target)
    if(NOT WIN32)
        return()
    endif()
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "FILE_NAME;DESCRIPTION" "")
    if(NOT arg_FILE_NAME OR NOT arg_DESCRIPTION)
        message(FATAL_ERROR "ray_version_resource(${target}): FILE_NAME and DESCRIPTION are required")
    endif()
    # The four numbers of a Windows file version: major, minor, patch, 0.
    set(RAY_VR_MAJOR ${PROJECT_VERSION_MAJOR})
    set(RAY_VR_MINOR ${PROJECT_VERSION_MINOR})
    set(RAY_VR_PATCH ${PROJECT_VERSION_PATCH})
    if(RAY_VR_PATCH STREQUAL "")
        set(RAY_VR_PATCH 0)
    endif()
    set(RAY_VR_VERSION "${PROJECT_VERSION}")
    set(RAY_VR_FILE_NAME "${arg_FILE_NAME}")
    set(RAY_VR_DESCRIPTION "${arg_DESCRIPTION}")
    set(RAY_VR_INTERNAL_NAME "${target}")
    set(_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}_version.rc")
    configure_file("${PROJECT_SOURCE_DIR}/cmake/version.rc.in" "${_rc}" @ONLY)
    target_sources(${target} PRIVATE "${_rc}")
endfunction()
