#pragma once

#include "estimate.hpp"
#include "results.hpp"

#include <array>
#include <string>
#include <vector>

namespace dispatch {
namespace search = ew4::search;

inline constexpr int limit = 96;
inline constexpr int ordinary_width = 8;
inline constexpr int replies = 2;
struct Policy {
    int tail = 25;        // percent downside weight, 0..80
    int reserve = 14;     // cash preference, 0..40
    int decay = 9;        // percent per shift, 0..20
    int contest = 65;     // weight of rival profits, 0..100
    bool trained = true;
    bool extra = true;    // permit one independent regional offer
    bool operator==(const Policy&) const = default;
};

bool valid(const Policy& p);
std::string profile(const Policy& p);
Policy parse_profile(std::string_view text);

struct Offer : search::Assessment {
    Manifest loads = idle;
    int id = -1;
    bool feasible = false, extra = false;
    int forecast{}, bill{};
    int reply = -1, counter = -1, draw = -1;
    bool operator==(const Offer&) const = default;
};
struct Cost {
    int preparations{}, reuses{}, predictions{}, simulated{}, rejections{};
    int genomes{}, reviews{}, refills{}, group_offers{};
    bool operator==(const Cost&) const = default;
};

struct Decision : search::SearchRecord<Offer> {
    Key observation{};
    int turn{}, side{};
    Cost cost{};
    std::vector<search::Trial> trials;
    std::vector<search::Panel> panels;
    void record(search::Trial trial) { trials.push_back(trial); }
    void record(search::Panel panel) { panels.push_back(panel); }
    search::ConditionalPath<3> screen_path{};
    search::ConditionalPath<3> conditioned(int slot) const;
    const Offer& winner() const { return candidates.at(chosen_candidate_id); }
    Command order() const { return {observation, turn, side, winner().loads}; }
};

// No live state, no solver-owned handle to the match and no reference to
// the environment's generators. External offers pass the same validator.
Decision decide(const Network& network, const View& v, const Policy& policy);
// Path details are requested explicitly only by the offline observer.
struct AuditedDecision : Decision {
    using Decision::record;
    std::vector<search::TreeVisit> paths;
    void record(const search::TreeVisit& v) { paths.push_back(v); }
};
AuditedDecision inspect_decision(const Network& network, const View& v, const Policy& policy);
Decision compare(const Network& network, const View& v, const Policy& policy,
                 const std::vector<Manifest>& proposed);
void reconcile(const Decision& d);
int encode(const Manifest& loads);

} // namespace dispatch
