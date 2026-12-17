# Include this file directly from a C++20 consumer. There are no link-time dependencies.
include_guard(GLOBAL)
get_filename_component(lab_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
foreach(module IN ITEMS algorithms search)
    add_library(strategy_lab_${module} INTERFACE)
    target_include_directories(strategy_lab_${module} INTERFACE "${lab_root}/src/${module}")
    target_compile_features(strategy_lab_${module} INTERFACE cxx_std_20)
    add_library(strategy_lab::${module} ALIAS strategy_lab_${module})
endforeach()
unset(lab_root)

function(strategy_lab_add_tests)
    if(Python3_Interpreter_FOUND)
        add_test(NAME portable-module-boundaries COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_modules.py")
        add_test(NAME portable-recourse COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_recourse.py")
        add_test(NAME portable-timeline COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_timeline.py")
        add_test(NAME portable-reports COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_reports.py")
        add_test(NAME portable-monitoring COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_monitoring.py")
        add_test(NAME portable-identification COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_identification.py" $<TARGET_FILE:switching-test>)
        add_test(NAME portable-staffing COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_staffing.py")
        add_test(NAME portable-resupply COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_resupply.py")
        add_test(NAME portable-channels COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_channels.py")
        add_test(NAME portable-contingent COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_contingent.py")
        add_test(NAME portable-awards COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_awards.py")
        add_test(NAME portable-coupling COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_coupling.py")
        add_test(NAME portable-paired-bounds COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_paired_bounds.py")
        add_test(NAME portable-computation COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_computation.py")
        add_test(NAME portable-stopping COMMAND "${Python3_EXECUTABLE}" -B -I -S
                 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/portable_stopping.py")
    endif()
    # The search fixtures cannot even see the math headers. The others use both.
    set(search_only bounded-search recourse continuation conditional-changes group-selection evolution portfolio paired-replies risk-bounds paired-bounds)
    foreach(test IN ITEMS ${search_only} shared-draw risk-random probability spatial distance-snapshot conditional-paths connection replenishment matching switching allocation forecast methods itinerary cover mixture)
        string(REPLACE "-" "_" source "${test}")
        add_executable(${test}-test "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/${source}_test.cpp")
        target_link_libraries(${test}-test PRIVATE strategy_lab::search)
        if(NOT test IN_LIST search_only)
            target_link_libraries(${test}-test PRIVATE strategy_lab::algorithms)
        endif()
        add_test(NAME ${test}-independent COMMAND ${test}-test)
    endforeach()
endfunction()

# Train and export a queue model outside either game. The test passes its
# compiled outputs back to an independent verifier, including uncertainty.
function(strategy_lab_add_calibration_test)
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    set(queue_fit "${CMAKE_CURRENT_BINARY_DIR}/queue_fit.hpp")
    set(probe "${root}/tests/portable_calibration.py")
    add_custom_command(OUTPUT "${queue_fit}"
        COMMAND "${Python3_EXECUTABLE}" -I -S -B "${probe}" --emit "${queue_fit}"
        DEPENDS "${probe}" "${root}/tools/strategy_lab/bayesian.py"
                "${root}/tools/strategy_lab/calibration.py" "${root}/tools/strategy_lab/cpp_export.py"
                "${root}/tools/strategy_lab/deployment.py"
        VERBATIM)
    add_executable(portable-calibration-test "${root}/tests/portable_calibration_test.cpp" "${queue_fit}")
    target_link_libraries(portable-calibration-test PRIVATE strategy_lab::algorithms)
    target_include_directories(portable-calibration-test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME portable-pooling COMMAND "${Python3_EXECUTABLE}" -I -S -B
             "${root}/tests/portable_pooling.py")
    add_test(NAME portable-calibration COMMAND "${Python3_EXECUTABLE}" -I -S -B
             "${probe}" --compare $<TARGET_FILE:portable-calibration-test>)
endfunction()
