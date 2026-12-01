# cam: Setups, operations, toolpath IR, generators. Allowed dependencies: PLAN.md section 1.1.
add_library(ray_cam STATIC
    cam_module.cpp
    engine.cpp   # ICamEngine, makeCamEngine (task T-032)
    setup.cpp    # resolveSetup, resolveSetupGeometry (task T-033)
    feeds.cpp    # computeFeeds (task T-048)
    cycletime.cpp # estimateCycleTime (task T-059)
    cycletime.h
    geom2d.cpp   # the shared 2D geometry core of the milling operations (task T-050)
    geom2d.h
    geom2d_clip.cpp
    geom2d_fit.cpp
    geom2d_internal.h
    geom2d_model.cpp
    holes.cpp    # recognizeHoles, orderHolesShortestPath (task T-034)
    link.cpp     # linking: leads, entries, retracts and stay-down links of the milling operations (task T-051)
    link.h
    link_internal.h
    link_order.cpp
    json.cpp     # the JSON reader of operation params (a copy of src/lib's; task T-035)
    json.h
    json_number.cpp
    json_number.h
    state.cpp    # OperationRegistry, operationInputHash (task T-032)
    state.h
    pattern.cpp # gap row 2.10: the copies of a patterned operation's toolpath
    pattern.h
    stock.cpp    # in-process stock: carried into a later setup's frame and sliced (task T-075)
    stock.h
    toolpath.cpp # Toolpath::serialize, deserialize, hash: the RCTP format
    toolpath_edit.cpp # feature gap B16: toolpath trimming and pass deletion (an operation's toolpath edits)
    toolpath_edit.h
    templates.cpp # operation templates: variables, rules, the plan of an application (task T-057)
    templates.h
    # Operation types (docs/operation_types.md): one set of files per type, the shared params reader, the registry.
    ops/builtin_ops.cpp # registerBuiltinOperationTypes
    ops/op_params.cpp   # params read against the type's schema (schemas/ops/<type>.schema.json)
    ops/op_params.h
    ops/drill.cpp       # "drill" (task T-035)
    ops/drill.h
    ops/drill_plan.cpp
    # T-056: "engrave" (with its font and text layout) and "threadmill"
    ops/engrave.cpp
    ops/engrave.h
    ops/engrave_font.cpp
    ops/engrave_font.h
    ops/engrave_plan.cpp
    ops/threadmill.cpp
    ops/threadmill.h
    ops/threadmill_plan.cpp
    ops/helicalbore.cpp # feature gap 10: "helicalbore", a hole bored with an end mill on a helix
    ops/helicalbore.h
    ops/face.cpp        # "face" (task T-052)
    ops/face.h
    ops/face_plan.cpp
    ops/contour2d.cpp   # "contour2d" (task T-053)
    ops/contour2d.h
    ops/contour2d_plan.cpp
    # T-055: "slot" and "chamfer2d", with the helpers they share
    ops/slot.cpp
    ops/slot.h
    ops/slot_plan.cpp
    ops/slot_common.cpp
    ops/slot_common.h
    ops/chamfer2d.cpp
    ops/chamfer2d.h
    ops/chamfer2d_plan.cpp
    ops/pocket2d.cpp    # "pocket2d" (task T-054)
    ops/pocket2d.h
    ops/pocket2d_plan.cpp
    ops/rest.cpp        # rest machining within a setup, shared by pocket2d and adaptive2d (gap A2)
    ops/rest.h
    # T-060: the constant-engagement engine of adaptive clearing; engine_adaptive* is a modified fork of FreeCAD's
    # Adaptive.cpp (LGPL-2.1-or-later, THIRD_PARTY.md)
    ops/adaptive2d/engine.cpp
    ops/adaptive2d/engine.h
    ops/adaptive2d/engine_adaptive.cpp
    ops/adaptive2d/engine_adaptive.h
    ops/adaptive2d/engine_offset.cpp # Clipper2's offsetting (BSL-1.0) with ray::dmath trigonometry
    ops/adaptive2d/engine_offset.h
    ops/adaptive2d/entry.cpp # T-063: every region entered (ramp, pre-drilled hole), links checked, reduced feed
    ops/adaptive2d/entry.h
    # T-061: "adaptive2d", the operation type on the engine and the entry planner
    ops/adaptive2d/op.cpp
    ops/adaptive2d/op.h
    ops/adaptive2d/op_plan.cpp
    # the depths of the area above a floor face and the area at each, shared by pocket2d and adaptive2d
    ops/area_depths.cpp
    ops/area_depths.h
    # after T-104 (gaps G1, G2): areas bounded by picked edges, down to a height (adaptive2d, pocket2d, slot)
    ops/edge_areas.cpp
    ops/edge_areas.h
    # after M3: the last-resort straight plunge of pocket2d, slot and adaptive2d with a centre-cutting tool
    ops/plunge_entry.cpp
    ops/plunge_entry.h
    # gap B3: "adaptive3d", 3D adaptive roughing by Z level against the part's shadow, on the shared 3D base (the part
    # mesh in the WCS with its BVH, and the shadow of the mesh above a height) that the surface operations build on
    ops/adaptive3d/op.cpp
    ops/adaptive3d/op.h
    ops/adaptive3d/op_plan.cpp
    ops/surface3d/part_mesh.cpp
    ops/surface3d/part_mesh.h
    ops/surface3d/shadow.cpp
    ops/surface3d/shadow.h
    # gap B3: 3D finishing, "parallel3d" (raster) and "waterline3d" (Z-level contours), on a drop-cutter against the
    # part mesh's BVH and what the two share (checks, the surface with its stock, reach, linking)
    ops/parallel3d/op.cpp
    ops/parallel3d/op.h
    ops/surface3d/drop_cutter.cpp
    ops/surface3d/drop_cutter.h
    ops/surface3d/finishing.cpp
    ops/surface3d/finishing.h
    ops/waterline3d/op.cpp
    ops/waterline3d/op.h
    # gap B3: more 3D finishing on the same base: "scallop3d" (a constant 3D stepover), "pencil3d" (along concave
    # corners), "flatarea3d" (the flat faces, by offset rings), and what they share (the surface on a grid,
    # contours, the distance along it; a pass laid on the surface, proven)
    ops/flatarea3d/op.cpp
    ops/flatarea3d/op.h
    ops/pencil3d/op.cpp
    ops/pencil3d/op.h
    ops/scallop3d/op.cpp
    ops/scallop3d/op.h
    ops/surface3d/cl_grid.cpp
    ops/surface3d/cl_grid.h
    ops/surface3d/drape.cpp
    ops/surface3d/drape.h
)
ray_module(ray_cam DETERMINISTIC)
target_link_libraries(ray_cam PRIVATE ray_core ray_kernel ray_naming ray_lib)
# Clipper2 (PLAN.md 2.1 "2D polygons") built with USINGZ: geom2d tags every vertex with the exact curve it came from.
find_package(Clipper2 CONFIG REQUIRED)
target_link_libraries(ray_cam PRIVATE Clipper2::Clipper2Z)

# The parameter schemas of the operation types (schemas/ops/<type>.schema.json), compiled in so the type returns its
# schema (IOperationType::paramsSchemaJson) and reads its defaults from the same text (ops/op_params.h), as src/lib
# compiles in its schemas. Changing a schema re-runs CMake, which rewrites the source. A new type adds its name here.
set(RAY_CAM_OP_SCHEMAS drill)
list(APPEND RAY_CAM_OP_SCHEMAS engrave threadmill) # T-056
list(APPEND RAY_CAM_OP_SCHEMAS face) # T-052
list(APPEND RAY_CAM_OP_SCHEMAS contour2d) # T-053
list(APPEND RAY_CAM_OP_SCHEMAS slot chamfer2d) # T-055
list(APPEND RAY_CAM_OP_SCHEMAS pocket2d) # T-054
list(APPEND RAY_CAM_OP_SCHEMAS adaptive2d) # T-061
list(APPEND RAY_CAM_OP_SCHEMAS adaptive3d) # gap B3
list(APPEND RAY_CAM_OP_SCHEMAS parallel3d waterline3d) # gap B3: 3D finishing
list(APPEND RAY_CAM_OP_SCHEMAS scallop3d) # gap B3: 3D scallop finishing
list(APPEND RAY_CAM_OP_SCHEMAS pencil3d) # gap B3: 3D pencil finishing
list(APPEND RAY_CAM_OP_SCHEMAS flatarea3d) # gap B3: 3D flat-area finishing
list(APPEND RAY_CAM_OP_SCHEMAS helicalbore) # feature gap 10
set(_entries "")
set(_arrays "")
foreach(_name IN LISTS RAY_CAM_OP_SCHEMAS)
    set(_file "${CMAKE_SOURCE_DIR}/schemas/ops/${_name}.schema.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
    file(READ "${_file}" _hex HEX)
    string(LENGTH "${_hex}" _hex_length)
    math(EXPR _size "${_hex_length} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
    string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],))" "\\1\n"
        _bytes "${_bytes}")
    string(APPEND _arrays "const unsigned char kOpSchema_${_name}[] = {\n${_bytes}0x00};\n")
    string(APPEND _entries "    {\"${_name}\", kOpSchema_${_name}, ${_size}},\n")
endforeach()
list(LENGTH RAY_CAM_OP_SCHEMAS _count)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/cam_op_schemas_data.cpp" CONTENT
"// Generated by src/cam/CMakeLists.txt from schemas/ops/*.schema.json. Do not edit.
#include <cstddef>
namespace ray::cam::ops::detail {
struct EmbeddedOpSchema {
    const char* name;
    const unsigned char* data;
    std::size_t size;
};
extern const EmbeddedOpSchema kEmbeddedOpSchemas[];
extern const std::size_t kEmbeddedOpSchemaCount;
namespace {
@_arrays@} // namespace
const EmbeddedOpSchema kEmbeddedOpSchemas[] = {
@_entries@};
const std::size_t kEmbeddedOpSchemaCount = @_count@;
} // namespace ray::cam::ops::detail
" @ONLY)
target_sources(ray_cam PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/cam_op_schemas_data.cpp")

# T-056: the engraving font (resources/fonts/raycad-single.rsf, engrave_font.h), compiled in as the schemas are, so a
# toolpath never depends on a file on disk. Changing the font re-runs CMake, which rewrites the source.
set(_font "${CMAKE_SOURCE_DIR}/resources/fonts/raycad-single.rsf")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_font}")
file(READ "${_font}" _hex HEX)
string(LENGTH "${_hex}" _hex_length)
math(EXPR _size "${_hex_length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],))" "\\1\n"
    _bytes "${_bytes}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/cam_engrave_font_data.cpp" CONTENT
"// Generated by src/cam/CMakeLists.txt from resources/fonts/raycad-single.rsf. Do not edit.
#include <cstddef>
namespace ray::cam::ops::detail {
extern const unsigned char kEngraveFontData[];
extern const std::size_t kEngraveFontSize;
const unsigned char kEngraveFontData[] = {
@_bytes@0x00};
const std::size_t kEngraveFontSize = @_size@;
} // namespace ray::cam::ops::detail
" @ONLY)
target_sources(ray_cam PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/cam_engrave_font_data.cpp")