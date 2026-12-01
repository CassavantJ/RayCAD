# doc unit tests: canonical JSON, number formatting, expressions, snapshot serialisation (task T-008); commands,
# undo, previews and change listeners (task T-009); the rebuilder, the import feature and rebuild scheduling (T-010).
add_executable(ray_doc_tests
    b9_reference_test.cpp # feature gap B9: reference geometry and extents
    commands_document_test.cpp
    commands_handlers_test.cpp
    commands_random_test.cpp
    direct_edit_test.cpp # T-082
    expr_test.cpp
    fillet_more_test.cpp # variable-radius and face fillets
    gap7_features_test.cpp # feature gap 7: mirror, patterns, shell, draft, split body
    gap7_perf_test.cpp # feature gap 7: large patterns, hidden ([gap7perf])
    gap7_robustness_test.cpp # feature gap 7: save, undo, upstream edits, references to copies
    hole_test.cpp
    json_test.cpp
    model_reference_test.cpp # T-081b: a reference as model.reference makes it, through a feature's schema
    number_test.cpp
    parametric_test.cpp
    rebuild_document_test.cpp
    rebuild_import_test.cpp
    rebuild_reuse_test.cpp
    rebuild_test.cpp
    sketch_stability_test.cpp
    sweep_features_test.cpp # rib, sweep and loft
    sketch_tool_commands_test.cpp
    sketch_dimension_commands_test.cpp
    sketch_origin_test.cpp
    sketch_projection_test.cpp # feature gap A4
    sketch_ellipse_test.cpp # feature gap A3
    sketch_solved_store_test.cpp
    state_test.cpp
    stl_import_test.cpp # feature gap B17: STL as a reference mesh body
    transform_body_test.cpp # T-077
)
# The rebuild tests use kernel shapes and element maps directly (PLAN.md 1.1 lets doc depend on kernel and naming).
target_link_libraries(ray_doc_tests PRIVATE ray_doc ray_kernel ray_naming ray_sketch ray_core Catch2::Catch2WithMain)
# json.h, json_number.h, expr.h, document_impl.h, rebuild.h and features/ are private to src/doc; test_dispatcher.h
# is the UI-thread double.
target_include_directories(ray_doc_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/doc" "${CMAKE_SOURCE_DIR}/tests/unit/core_jobs")
# T-082: the direct-edit tests take the S9 cases of a corpus part from the kernel's test helpers (directedit_testing.h,
# which includes no OCCT header), and read corpus parts.
target_include_directories(ray_doc_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/kernel")
# M6: the cancel of a rebuild while it resolves its references watches the resolver's checks of the token through the
# naming test hooks (naming_testing.h, which includes no kernel or OCCT header).
target_include_directories(ray_doc_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/naming")
# T-081b: model_reference_test.cpp checks a feature command's arguments with the validator the API's registry runs on
# every action (src/api schema.h and its JSON value, private to src/api: compiled in here, included as "api/...").
target_sources(ray_doc_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/api/json.cpp" "${CMAKE_SOURCE_DIR}/src/api/schema.cpp")
target_include_directories(ray_doc_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(ray_doc_tests PRIVATE RAY_CORPUS_DIR="${CMAKE_SOURCE_DIR}/tests/corpus/files"
    RAY_CORPUS_ROOT_DIR="${CMAKE_SOURCE_DIR}/tests/corpus")
# Golden snapshot files; tests/lint/check_doc_schema.py validates the same files against schemas/doc*.schema.json.
# The import tests read the small STEP and IGES files of the kernel tests.
target_compile_definitions(ray_doc_tests PRIVATE RAY_DOC_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
    RAY_DOC_KERNEL_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/unit/kernel/data")
# Less its [wallclock] cases, which ray_doc_tests_wallclock runs alone (tests/tiers.cmake).
add_test(NAME ray_doc_tests COMMAND ray_doc_tests "~[wallclock]")
set_property(TARGET ray_doc_tests PROPERTY FOLDER "tests")
ray_test_runtime_path(ray_doc_tests)
# T-082: a rebuild cancelled in a slow face deletion (NIST CTC 05 fillets) is released within 100 ms. A hidden test
# case of the suite, run here alone (tests/tiers.cmake: RAY_SERIAL_TESTS).
add_test(NAME ray_doc_directedit_cancel COMMAND ray_doc_tests "[directedit-cancel]")
ray_test_runtime_path(ray_doc_directedit_cancel)
set_tests_properties(ray_doc_directedit_cancel PROPERTIES TIMEOUT 600)

# The S4 part as document features judged by the T-081a naming oracle (task T-096). The oracle library and the
# harness and scenario library of tests/naming/oracle (ray_naming_harness) are linked here unchanged (not copied).
set(RAY_ORACLE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/tests/naming/oracle")
add_executable(ray_doc_s4_tests
    s4_document_test.cpp
    rebuild_bench_test.cpp)
target_link_libraries(ray_doc_s4_tests PRIVATE ray_naming_harness ray_naming_oracle ray_doc ray_naming ray_kernel
    ray_sketch ray_core Catch2::Catch2WithMain)
target_include_directories(ray_doc_s4_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/doc" "${RAY_ORACLE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/tests/unit/core_jobs")
target_compile_definitions(ray_doc_s4_tests PRIVATE RAY_ORACLE_DIR="${RAY_ORACLE_SOURCE_DIR}"
    RAY_GOLDEN_GEOMETRY_DIR="${CMAKE_SOURCE_DIR}/tests/golden/geometry"
    RAY_DOC_KERNEL_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/unit/kernel/data")
set_property(TARGET ray_doc_s4_tests PROPERTY FOLDER "tests")
add_test(NAME ray_doc_s4 COMMAND ray_doc_s4_tests "[s4doc]")
ray_test_runtime_path(ray_doc_s4)
set_tests_properties(ray_doc_s4 PROPERTIES TIMEOUT 3600)
add_test(NAME ray_doc_s4_revolve COMMAND ray_doc_s4_tests "[s4doc-revolve]")
ray_test_runtime_path(ray_doc_s4_revolve)
set_tests_properties(ray_doc_s4_revolve PROPERTIES TIMEOUT 3600)
# The S4 part with its hole sweeps made by the hole feature (task T-097).
add_test(NAME ray_doc_s4_hole COMMAND ray_doc_s4_tests "[s4doc-hole]")
ray_test_runtime_path(ray_doc_s4_hole)
set_tests_properties(ray_doc_s4_hole PROPERTIES TIMEOUT 3600)
# Incremental rebuild of a 100-feature part (PLAN.md section 9) and the geometry goldens (tests/golden/geometry).
# T-081b round 6: the harness gives the resolver what the document gives (placements, feature kind by feature kind).
add_test(NAME ray_doc_s4_parity COMMAND ray_doc_s4_tests "[s4doc-parity]")
ray_test_runtime_path(ray_doc_s4_parity)
set_tests_properties(ray_doc_s4_parity PROPERTIES TIMEOUT 600)
add_test(NAME ray_doc_rebuild_bench COMMAND ray_doc_s4_tests "[rebuild-bench]")
ray_test_runtime_path(ray_doc_rebuild_bench)
set_tests_properties(ray_doc_rebuild_bench PROPERTIES TIMEOUT 1800)
add_test(NAME ray_doc_golden_geometry COMMAND ray_doc_s4_tests "[golden-geometry]")
ray_test_runtime_path(ray_doc_golden_geometry)
