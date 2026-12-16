cmake_minimum_required(VERSION 3.20)
project(Relay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/W4 /WX /permissive- /utf-8 /EHsc)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()
get_filename_component(PORTABLE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_library(relay_rules STATIC network.cpp rules.cpp belief.cpp traffic.cpp journal.cpp)
include("${PORTABLE_ROOT}/cmake/StrategyLab.cmake")
target_link_libraries(relay_rules PUBLIC strategy_lab::algorithms strategy_lab::search)
add_executable(relay_sample sample.cpp)
target_link_libraries(relay_sample PRIVATE relay_rules)
add_executable(relay_timetable timetable.cpp)
target_link_libraries(relay_timetable PRIVATE relay_rules)
enable_testing()
find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
strategy_lab_add_tests()
add_subdirectory("../fair" fair)
add_executable(relay_rules_test rules_test.cpp)
target_link_libraries(relay_rules_test PRIVATE relay_rules)
add_test(NAME relay_rules COMMAND relay_rules_test "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")

set(RELAY_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/dispatch_model.hpp" CACHE FILEPATH "Fitted relay header")
option(RELAY_COLLECT_ONLY "Build just the event collector and rule tests" OFF)
if(NOT RELAY_COLLECT_ONLY)
    # The configured input is copied, so an alternate model cannot be shadowed
    # by a same-named file beside the source. Normalize Git checkout endings.
    configure_file("${RELAY_MODEL}" "${CMAKE_CURRENT_BINARY_DIR}/relay_fit.hpp" COPYONLY)
    file(READ "${RELAY_MODEL}" model_source)
    string(REPLACE "\r\n" "\n" model_source "${model_source}")
    string(SHA256 model_sha "${model_source}")
    add_library(relay_model INTERFACE)
    target_include_directories(relay_model INTERFACE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(relay_model INTERFACE RELAY_MODEL_SHA256="${model_sha}")
    target_link_libraries(relay_model INTERFACE relay_rules)
    add_library(relay_strategy STATIC planner.cpp catalog.cpp generate.cpp regions.cpp)
    target_link_libraries(relay_strategy PUBLIC relay_model)
    add_executable(relay play.cpp)
    target_link_libraries(relay PRIVATE relay_strategy)

    # Bind exact rule, solver and planner inputs, independent of local paths.
    file(GLOB sources CONFIGURE_DEPENDS RELATIVE "${PORTABLE_ROOT}"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp"
        "${PORTABLE_ROOT}/src/algorithms/*.hpp" "${PORTABLE_ROOT}/src/search/*.hpp")
    list(SORT sources)
    set(identity "relay-build-v1")
    foreach(item IN LISTS sources)
        if(item MATCHES "(_test.cpp|dispatch_model.hpp|sample.cpp|predict.cpp|timetable.cpp)$")
            continue()
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PORTABLE_ROOT}/${item}")
        file(READ "${PORTABLE_ROOT}/${item}" source_text)
        string(REPLACE "\r\n" "\n" source_text "${source_text}")
        string(SHA256 digest "${source_text}")
        string(APPEND identity "|${item}=${digest}")
    endforeach()
    string(SHA256 source_sha "${identity}")
    target_compile_definitions(relay PRIVATE RELAY_SOURCE_SHA256="${source_sha}")
    add_executable(relay_matching matching_test.cpp)
    target_link_libraries(relay_matching PRIVATE relay_strategy)
    add_test(NAME relay_matching COMMAND relay_matching "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_capital working_capital_test.cpp)
    target_link_libraries(relay_capital PRIVATE relay_strategy)
    add_test(NAME relay_capital COMMAND relay_capital "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_replan replan_test.cpp)
    target_link_libraries(relay_replan PRIVATE relay_strategy)
    add_test(NAME relay_replan COMMAND relay_replan "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_recourse recourse_test.cpp)
    target_link_libraries(relay_recourse PRIVATE relay_strategy)
    add_test(NAME relay_recourse COMMAND relay_recourse "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_regions regions_test.cpp)
    target_link_libraries(relay_regions PRIVATE relay_strategy)
    add_test(NAME relay_regions COMMAND relay_regions "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_priority priority_test.cpp scenarios_test.cpp)
    target_link_libraries(relay_priority PRIVATE relay_strategy)
    target_compile_definitions(relay_priority PRIVATE RELAY_AUDITOR_SHA256="${source_sha}")
    add_test(NAME relay_deferred COMMAND relay_priority "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt" --deferred)
    add_executable(relay_visits tree_test.cpp)
    target_link_libraries(relay_visits PRIVATE relay_strategy)
    add_test(NAME relay_visits COMMAND relay_visits "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_balances remaining_test.cpp)
    target_link_libraries(relay_balances PRIVATE relay_strategy)
    add_test(NAME relay_balances COMMAND relay_balances "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_contracts contracts_test.cpp)
    target_link_libraries(relay_contracts PRIVATE relay_strategy)
    add_executable(relay_strategy_test strategy_test.cpp)
    target_link_libraries(relay_strategy_test PRIVATE relay_strategy)
    add_test(NAME relay_strategy COMMAND relay_strategy_test "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
    add_executable(relay_predict predict.cpp)
    target_link_libraries(relay_predict PRIVATE relay_model)
    if(Python3_Interpreter_FOUND)
        add_test(NAME relay_contracts COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/contracts.py" $<TARGET_FILE:relay_contracts>
            "${CMAKE_CURRENT_SOURCE_DIR}/networks.txt")
        add_test(NAME portable-research COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/portable_research.py")
        strategy_lab_add_calibration_test()
        if(NOT CMAKE_CROSSCOMPILING)
            # The extractor receives only public counts. Recompile the same
            # transformation with a model fitted without any holdout labels.
            add_executable(relay_counts outlook_test.cpp)
            target_link_libraries(relay_counts PRIVATE strategy_lab::algorithms)
            set(outlook "${CMAKE_CURRENT_BINARY_DIR}/outlook_fit.hpp")
            set(offline "${CMAKE_CURRENT_SOURCE_DIR}/outlook.py")
            file(GLOB lab_python CONFIGURE_DEPENDS "${PORTABLE_ROOT}/tools/strategy_lab/*.py")
            add_custom_command(OUTPUT "${outlook}"
                COMMAND "${Python3_EXECUTABLE}" -I -S -B "${offline}" $<TARGET_FILE:relay_counts>
                        --emit "${outlook}"
                DEPENDS relay_counts "${offline}" fit.py events.tsv ${lab_python}
                VERBATIM)
            add_executable(relay_outlook outlook_test.cpp "${outlook}")
            target_compile_definitions(relay_outlook PRIVATE RELAY_OUTLOOK_FIT)
            target_include_directories(relay_outlook PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
            target_link_libraries(relay_outlook PRIVATE strategy_lab::algorithms)
            add_test(NAME relay_outlook COMMAND "${Python3_EXECUTABLE}" -I -S -B "${offline}"
                     $<TARGET_FILE:relay_counts> --predictor $<TARGET_FILE:relay_outlook>)
        endif()
        if(NOT CMAKE_CROSSCOMPILING AND RELAY_MODEL STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/dispatch_model.hpp")
            add_test(NAME relay_scenarios COMMAND "${Python3_EXECUTABLE}" -B -I -S
                "${CMAKE_CURRENT_SOURCE_DIR}/scenarios.py" $<TARGET_FILE:relay_priority>)
            add_test(NAME relay_priority COMMAND "${Python3_EXECUTABLE}" -B -I -S
                "${CMAKE_CURRENT_SOURCE_DIR}/priority.py" $<TARGET_FILE:relay_priority>)
        endif()
        add_test(NAME relay_timetable COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/timetable.py" --exe $<TARGET_FILE:relay_timetable>)
        add_test(NAME relay_panel_bounds COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/portable_panels.py")
        add_test(NAME relay_continuation COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/portable_continuation.py")
        add_test(NAME relay_archive COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/verify_archive.py")
        add_test(NAME relay_tamper COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/archive_check.py")
        add_test(NAME relay_viewer COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/demo_check.py" "$<TARGET_FILE:relay>")
        add_test(NAME relay_replay COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/replay_check.py" "$<TARGET_FILE:relay>" "${RELAY_MODEL}")
        add_test(NAME relay_fit COMMAND "${Python3_EXECUTABLE}" -B -I -S
            "${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py" "$<TARGET_FILE:relay_sample>"
            "$<TARGET_FILE:relay_predict>" "${RELAY_MODEL}")
    endif()
endif()
