#pragma once

#include "rules/theater_scsa.hpp"

#include <optional>
#include <stdexcept>

namespace ew4::harvest {

// Selection must follow the same axis that received the mission override.
// A second eligible axis can have an identical recommendation by coincidence.
inline std::optional<rules::TheaterDirective> intervention(
    const rules::SubFrontFeatureSample& sample, rules::FrontMission requested, int start) {
    using rules::FrontMission;
    if (sample.primary_subfront < 0 || sample.primary_subfront > 1 ||
        sample.subfront_index < 0 || sample.subfront_index > 1) {
        throw std::logic_error("Missing subfront identity");
    }
    if (sample.subfront_index != sample.primary_subfront) return std::nullopt;
    if (requested != sample.mission ||
        (requested != FrontMission::advance && requested != FrontMission::defend && requested != FrontMission::regroup)) {
        throw std::logic_error("Counterfactual mission mismatch");
    }
    rules::TheaterDirective d{};
    d.sector = sample.sector;
    d.mission = sample.mission;
    if (d.mission == FrontMission::regroup) {
        d.target = sample.depth_fallback_tile >= 0 ? sample.depth_fallback_tile : sample.key_city_tile;
    } else if (d.mission == FrontMission::defend) {
        d.target = sample.key_city_tile >= 0 ? sample.key_city_tile : sample.target_tile;
    } else {
        d.target = sample.target_tile >= 0 ? sample.target_tile : sample.key_city_tile;
    }
    d.priority = 90;
    d.committed_round = start;
    d.reviewed_round = start;
    return d;
}

} // namespace ew4::harvest
