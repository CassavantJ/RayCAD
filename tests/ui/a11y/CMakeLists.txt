# The accessibility audit (task T-103): Catch2 driving the real application window through its main states (the start
# screen, Design with a part and its panels and tools, CAM, Simulate, the dialogs). In each, every control shown must
# be reachable by Tab and labelled for screen readers (../a11y_audit.h).
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick Test)

add_executable(ray_ui_a11y_tests a11y_test.cpp ../a11y_audit.cpp ../contrast_audit.cpp ../layout_audit.cpp)
target_link_libraries(ray_ui_a11y_tests PRIVATE ray_ui ray_render ray_api Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick
                                                Qt6::Test Catch2::Catch2)
# The replace dialog's state writes a new revision of a part as STEP (kernel::exportStep).
target_link_libraries(ray_ui_a11y_tests PRIVATE ray_kernel)
# The read-only notice's state holds a document's write lock as another session would (store::IDocumentFile).
target_link_libraries(ray_ui_a11y_tests PRIVATE ray_store)
# The private headers of src/ui (AppHost, ...); the CAM engine tests' test-only operation type and library JSON.
target_include_directories(ray_ui_a11y_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/ui" "${CMAKE_SOURCE_DIR}/tests/unit/cam")
target_compile_definitions(ray_ui_a11y_tests PRIVATE RAY_CORPUS_ROOT_DIR="${CMAKE_SOURCE_DIR}/tests/corpus")
set_property(TARGET ray_ui_a11y_tests PROPERTY FOLDER "tests")

# Keyboard and labels; the text contrast (../contrast_audit.h) in both themes over black and white backdrops.
add_test(NAME ray_ui_a11y_tests COMMAND ray_ui_a11y_tests "~[contrast]~[scale]")
add_test(NAME ray_ui_a11y_contrast COMMAND ray_ui_a11y_tests "[contrast]")
foreach(_test IN ITEMS ray_ui_a11y_tests ray_ui_a11y_contrast)
    set_tests_properties(${_test} PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 4)
    ray_test_runtime_path(${_test} QT)
    get_test_property(${_test} ENVIRONMENT_MODIFICATION _mods)
    if(NOT _mods)
        set(_mods)
    endif()
    list(APPEND _mods "QSG_NO_VSYNC=set:1")
    set_tests_properties(${_test} PROPERTIES ENVIRONMENT_MODIFICATION "${_mods}")
endforeach()
# The layout (../layout_audit.h) at 100, 125, 150, 200 and 250 %: the monitor's own scaling off, so the device pixel
# ratio is exactly the factor; the window is the default 1440 x 900 or what fits the test screen at that scale.
foreach(_scale 1 1.25 1.5 2 2.5)
    string(REPLACE "." "_" _name "${_scale}")
    set(_test ray_ui_a11y_scale_${_name})
    add_test(NAME ${_test} COMMAND ray_ui_a11y_tests "[scale]")
    set_tests_properties(${_test} PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 4)
    ray_test_runtime_path(${_test} QT)
    get_test_property(${_test} ENVIRONMENT_MODIFICATION _mods)
    if(NOT _mods)
        set(_mods)
    endif()
    list(APPEND _mods "QSG_NO_VSYNC=set:1" "QT_ENABLE_HIGHDPI_SCALING=set:0" "QT_SCALE_FACTOR=set:${_scale}"
         "RAY_TEST_SCALE=set:${_scale}")
    set_tests_properties(${_test} PROPERTIES ENVIRONMENT_MODIFICATION "${_mods}")
endforeach()
