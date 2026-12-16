cmake_minimum_required(VERSION 3.22)
project(ew4_rebuild LANGUAGES CXX)

function(ew4_strict_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

if(MSVC)
    add_compile_options(/W4 /WX)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(ew4_rules STATIC
    src/rules/battle_random.cpp
    src/rules/platform_random.cpp
    src/rules/strategy_random.cpp
    src/rules/commander_quote.cpp
    src/rules/trigger_effect.cpp
    src/rules/tile_damage.cpp
    src/rules/attack_action.cpp
    src/rules/damage.cpp
    src/rules/damage_formula.cpp
    src/rules/steady_attack.cpp
    src/rules/hex_grid.cpp
    src/rules/combat_inputs.cpp
    src/rules/attack_targets.cpp
    src/rules/city_simulation.cpp
    src/rules/fortification_mechanics.cpp
    src/rules/unit_progression.cpp
    src/rules/morale.cpp
    src/rules/fire.cpp
    src/rules/unit_turn.cpp
    src/rules/item_action.cpp
    src/rules/country_turn.cpp
    src/rules/battle_turn.cpp
    src/rules/ai_tactics.cpp
    src/rules/ai_engagement.cpp
    src/rules/ai_garrison.cpp
    src/rules/ai_combat_forecast.cpp
    src/rules/ai_influence.cpp
    src/rules/ai_strategy.cpp
    src/rules/cards.cpp
    src/rules/card_action.cpp
    src/rules/trade.cpp
    src/rules/ai_production.cpp
    src/rules/ai_production_plan.cpp
    src/rules/commander_assignment.cpp
    src/rules/commander_progression.cpp
    src/rules/commander_synergy.cpp
    src/rules/headquarters.cpp
    src/rules/field_supply.cpp
    src/rules/supply_projection.cpp
    src/rules/ai_front.cpp
    src/rules/ai_front_economy.cpp
    src/rules/calibrated_combat_model.cpp
    src/rules/theater_visibility.cpp
    src/rules/theater_belief_propagation.cpp
    src/rules/theater_belief.cpp
    src/rules/theater_diplomacy.cpp
    src/rules/theater_scsa_geometry.cpp
    src/rules/theater_scsa.cpp
    src/rules/theater_ismcts.cpp
    src/rules/theater_forward_state.cpp
    src/rules/theater_forward_model.cpp
    src/rules/theater_joint_intel.cpp
    src/rules/theater_joint_candidates.cpp
    src/rules/theater_joint_tree.cpp
    src/rules/ai_coastal.cpp
    src/rules/ai_oep_scan.cpp
    src/rules/ai_oep_sim.cpp
    src/rules/ai_oep_rollout.cpp
    src/rules/ai_oep_supply.cpp
    src/rules/ai_oep_portfolio.cpp
    src/rules/ai_oep_clearance.cpp
    src/rules/ai_oep_cluster.cpp
    src/rules/ai_oep_search.cpp
    src/rules/theater_surge_entry.cpp
    src/rules/theater_joint_surge.cpp
    src/rules/ai_oep_surge.cpp
    src/rules/ai_surge_execution.cpp
    src/rules/ai_oep_wavefront.cpp
    src/rules/ai_oep_tactics.cpp
    src/rules/decision_observer.cpp
    src/rules/ai_plan.cpp
    src/rules/ai_execution.cpp
    src/rules/movement.cpp
    src/rules/movement_action.cpp
    src/rules/territory.cpp
    src/rules/battle_outcome.cpp
)
option(EW4_1805_CANDIDATE "Use the integrated policy for enhanced 1805 decisions" OFF)
# Reject misspelled or unexpanded shell arguments before a control
# silently acquires the candidate policy. Keep the common boolean forms.
string(TOUPPER "${EW4_1805_CANDIDATE}" ew4_candidate_mode)
if(NOT ew4_candidate_mode MATCHES "^(ON|OFF|YES|NO|TRUE|FALSE|Y|N|1|0)$")
    message(FATAL_ERROR "EW4_1805_CANDIDATE requires a boolean (ON or OFF)")
endif()
unset(ew4_candidate_mode)
if(EW4_1805_CANDIDATE)
    target_compile_definitions(ew4_rules PUBLIC EW4_1805_CANDIDATE=1)
endif()
target_include_directories(ew4_rules PUBLIC src)
target_compile_features(ew4_rules PUBLIC cxx_std_20)
ew4_strict_warnings(ew4_rules)

add_library(ew4_reference STATIC
    src/reference/save_header.cpp
    src/reference/battle_data.cpp
)
target_include_directories(ew4_reference PUBLIC src)
target_compile_features(ew4_reference PUBLIC cxx_std_20)
ew4_strict_warnings(ew4_reference)

add_executable(ew4-inspect tools/inspect_save.cpp)
target_link_libraries(ew4-inspect PRIVATE ew4_reference)
add_executable(ew4-data tools/inspect_data.cpp)
target_link_libraries(ew4-data PRIVATE ew4_reference)

add_library(ew4_content STATIC src/content/combat_catalog.cpp src/content/combat_position.cpp)
target_include_directories(ew4_content PUBLIC src)
target_compile_features(ew4_content PUBLIC cxx_std_20)
target_link_libraries(ew4_content PUBLIC ew4_rules ew4_reference)
ew4_strict_warnings(ew4_content)

add_library(ew4_persistence STATIC
    src/persistence/game_save.cpp
    src/persistence/save_validation.cpp
    src/persistence/save_store.cpp
    src/persistence/battle_slots.cpp
)
target_include_directories(ew4_persistence PUBLIC src)
target_compile_features(ew4_persistence PUBLIC cxx_std_20)
target_link_libraries(ew4_persistence PUBLIC ew4_rules ew4_runtime)
ew4_strict_warnings(ew4_persistence)

add_library(ew4_runtime STATIC
    src/runtime/new_game.cpp
    src/runtime/tutorial.cpp
    src/runtime/battle_messages.cpp
    src/runtime/career_state.cpp
    src/runtime/campaign_progress.cpp
    src/runtime/campaign_technology.cpp
    src/runtime/item_inventory.cpp
    src/runtime/conquest_progress.cpp
    src/runtime/academy.cpp
    src/runtime/achievements.cpp
    src/runtime/product_grants.cpp
)
target_link_libraries(ew4_runtime PUBLIC ew4_content)
add_executable(ew4-play-scenarios tools/play_scenarios.cpp)
target_link_libraries(ew4-play-scenarios PRIVATE ew4_runtime ew4_persistence)
add_executable(ew4-playthrough tools/playthrough.cpp tools/stage0b_trace.cpp)
target_link_libraries(ew4-playthrough PRIVATE ew4_runtime ew4_persistence)
add_executable(ew4-compare-reference-round tools/compare_reference_round.cpp)
target_link_libraries(ew4-compare-reference-round PRIVATE ew4_runtime)

add_library(ew4_presentation STATIC src/presentation/bitmap_text.cpp src/presentation/battle_motion.cpp)
target_include_directories(ew4_presentation PUBLIC src)
target_compile_features(ew4_presentation PUBLIC cxx_std_20)
ew4_strict_warnings(ew4_presentation)

option(EW4_WITH_GLOBAL_EXPANSION "Build the optional non-original 1805 world map" OFF)
if(EW4_WITH_GLOBAL_EXPANSION)
    add_library(ew4_global STATIC
        src/global/global_world.cpp
        src/global/global_world_loader.cpp
        src/global/global_diplomacy.cpp
        src/global/global_combat.cpp
        src/global/global_movement.cpp
        src/global/global_turn.cpp
        src/global/global_logistics.cpp
        src/global/global_production.cpp
        src/global/global_strategy.cpp
        src/global/global_save.cpp
        src/global/global_v05.cpp
    )
    target_include_directories(ew4_global PUBLIC src)
    target_link_libraries(ew4_global PUBLIC ew4_rules)
    target_compile_features(ew4_global PUBLIC cxx_std_20)

    add_library(ew4_gles_scene STATIC
        src/gles/gles_scene.cpp
        src/gles/map_camera.cpp
    )
    target_include_directories(ew4_gles_scene PUBLIC src)
    target_link_libraries(ew4_gles_scene PUBLIC ew4_global)
    target_compile_features(ew4_gles_scene PUBLIC cxx_std_20)
    ew4_strict_warnings(ew4_global)
    ew4_strict_warnings(ew4_gles_scene)
endif()

if(ANDROID)
    foreach(ew4_static_lib IN ITEMS ew4_rules ew4_reference ew4_content ew4_persistence ew4_runtime ew4_presentation)
        set_target_properties(${ew4_static_lib} PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN YES)
    endforeach()
    if(EW4_WITH_GLOBAL_EXPANSION)
        set_target_properties(ew4_global ew4_gles_scene PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN YES)
    endif()
    add_library(ew4_android SHARED
        android/native_game.cpp
        android/career_snapshot.cpp
        android/display_json.cpp
        android/native_text.cpp
    )
    target_link_libraries(ew4_android PRIVATE ew4_runtime ew4_persistence ew4_presentation android log)
    if(EW4_WITH_GLOBAL_EXPANSION)
        target_sources(ew4_android PRIVATE
            android/native_global_gles.cpp
            android/world_snapshot.cpp
            android/world_action_json.cpp
            android/world_overlay_json.cpp
            android/world_selection_json.cpp
            android/world_details_json.cpp
            src/gles/gles_renderer.cpp
        )
        target_link_libraries(ew4_android PRIVATE ew4_global ew4_gles_scene GLESv3)
    endif()
    set_target_properties(ew4_android PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES)
    target_compile_features(ew4_android PRIVATE cxx_std_20)
    target_compile_options(ew4_android PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_link_options(ew4_android PRIVATE -Wl,-z,max-page-size=16384 -Wl,--exclude-libs,ALL)
endif()

include(CTest)
include(cmake/Tests.cmake)
