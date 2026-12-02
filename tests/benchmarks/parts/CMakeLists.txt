# The benchmark parts BP1 to BP3 of PLAN.md section 12.3 (task T-104): each modelled and programmed from nothing through
# the app's actions (BPn/bpN.cpp), stored as BPn/BPn.raycad, its setups sheeted and posted with every shipped post, the
# programs read back by the T-043 interpreter and compared with the goldens in tests/golden/benchmarks/BPn/.
# parts_test.cpp says how to write the produced files. docs/proving/ is the checklist for running them on a machine.
add_executable(ray_bench_parts
    parts_test.cpp
    combos_test.cpp # CAM testing pass: combinations of features posted, verified and simulated together
    bench_part.cpp
    bench_part.h
    BP1/bp1.cpp
    BP2/bp2.cpp
    BP3/bp3.cpp
    SW/sweep.cpp
)
target_link_libraries(ray_bench_parts PRIVATE ray_roundtrip_compare ray_gcode_interp ray_api ray_store ray_doc ray_cam
    ray_sim ray_post ray_naming ray_kernel ray_lib ray_core Catch2::Catch2WithMain)
target_include_directories(ray_bench_parts PRIVATE "${CMAKE_SOURCE_DIR}/tests/unit/post/roundtrip")
target_compile_definitions(ray_bench_parts PRIVATE RAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_property(TARGET ray_bench_parts PROPERTY FOLDER "tests")
# The stored documents against the builders (no generation), and per part the generation, setup sheets, six posts and
# the round trip: 2 to 4 s each in Release on the development machine, so all in the quick tier (tests/tiers.cmake).
add_test(NAME ray_bench_parts_documents COMMAND ray_bench_parts "[documents]")
# Feature B14: every posted program read back by src/gcode, compared with its toolpaths and simulated: one post per part
# in the quick tier, every shipped post on every part in the slow tier (tests/tiers.cmake).
add_test(NAME ray_bench_parts_verifypost COMMAND ray_bench_parts "[verifypost]")
ray_test_runtime_path(ray_bench_parts_verifypost)
add_test(NAME ray_bench_parts_verifypostall COMMAND ray_bench_parts "[verifypostall]")
set_tests_properties(ray_bench_parts_verifypostall PROPERTIES TIMEOUT 1800)
ray_test_runtime_path(ray_bench_parts_verifypostall)
ray_test_runtime_path(ray_bench_parts_documents)
# The control's cutter compensation in the simulation (BP3's G41 profile), and the combinations of features
# (combos_test.cpp), each in a process of its own.
add_test(NAME ray_bench_parts_simcomp COMMAND ray_bench_parts "[simcomp]")
add_test(NAME ray_bench_parts_combos COMMAND ray_bench_parts "[combos]")
ray_test_runtime_path(ray_bench_parts_simcomp)
ray_test_runtime_path(ray_bench_parts_combos)
# Feature B14: a back bore (G87) compared where it cuts (quick tier).
add_test(NAME ray_bench_parts_verifyg87 COMMAND ray_bench_parts "[verifyg87]")
ray_test_runtime_path(ray_bench_parts_verifyg87)
# Feature B14: the posted-program sweep, every operation type through every shipped post (slow tier, tests/tiers.cmake).
add_test(NAME ray_bench_parts_verifysweep COMMAND ray_bench_parts "[verifysweep]")
set_tests_properties(ray_bench_parts_verifysweep PROPERTIES TIMEOUT 7200)
ray_test_runtime_path(ray_bench_parts_verifysweep)
foreach(_part bp1 bp2 bp3)
    add_test(NAME ray_bench_parts_${_part} COMMAND ray_bench_parts "[${_part}]")
    ray_test_runtime_path(ray_bench_parts_${_part})
endforeach()
