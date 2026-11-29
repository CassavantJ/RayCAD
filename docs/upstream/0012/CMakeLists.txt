# Builds the reproducer against an installed OCCT 8.0:
#   cmake -S . -B build -DOpenCASCADE_DIR=<folder holding OpenCASCADEConfig.cmake>
#   cmake --build build --config Release
cmake_minimum_required(VERSION 3.16)
project(occt_cancel_repro CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(OpenCASCADE REQUIRED)
add_executable(repro_cancel repro_cancel.cxx)
target_include_directories(repro_cancel PRIVATE ${OpenCASCADE_INCLUDE_DIR})
target_link_libraries(repro_cancel PRIVATE TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim
                                           TKBO TKShHealing TKXSBase TKDE TKDESTEP)
if(MSVC)
  target_compile_definitions(repro_cancel PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
