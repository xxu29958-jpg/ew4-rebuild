#include "operator_fixture.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_belief.hpp"

namespace {
using namespace operator_test;

TheaterBeliefState project(const Fixture& f) {
    const auto& b = f.g.position;
    const auto visible = compute_theater_visibility(b, f.defs, 0);
    return build_theater_belief_state(b, f.defs, f.g.battle, 0, visible);
}

void unchanged(const TheaterBeliefState& a, const TheaterBeliefState& b) {
    expect(a.sector_beliefs == b.sector_beliefs && a.updated_contacts == b.updated_contacts &&
               a.updated_sector_posture_priors == b.updated_sector_posture_priors &&
               a.vanished_contacts == b.vanished_contacts && a.tile_beliefs == b.tile_beliefs &&
               a.hostile_strategies == b.hostile_strategies && a.enemy_sample_seed == b.enemy_sample_seed &&
               a.info_set_hash == b.info_set_hash, "belief changed without observations");
}

void consistent(bool active, bool disable) {
    Fixture f;
    auto& b = f.g.position;
    f.defs.ai_ablation.disable_dbn_belief = disable;
    auto& n = b.countries.at(0);
    n.sector_posture_prior[0] = {150, 175, 225, 100, 350};
    const auto prior = n.sector_posture_prior;
    const CandidateDecision scope(0, active);
    auto initial = project(f);
    const auto t = apply_theater_joint_plan(b, f.defs, f.g.battle, 0);
    const bool defer = CandidateDecision::active(0) && !disable;
    expect(t.sector_posture_priors == initial.updated_sector_posture_priors, "wrong national input");
    expect(n.sector_posture_prior == (defer ? prior : t.sector_posture_priors), "wrong posture clock");
    expect(n.observed_contacts == t.contacts && t.contacts.contains(f.intent.defender), "stale direct sightings");
    if (!defer) return;
    unchanged(initial, project(f));
    const auto after = cold(f.g, f.defs);
    expect(after.position.countries.at(0).sector_posture_prior == prior, "mid-turn save lost the entry distribution");
    // The same receipt is idempotent. New visible strength still matters.
    const auto again = apply_theater_joint_plan(b, f.defs, f.g.battle, 0);
    expect(again.sector_posture_priors == t.sector_posture_priors, "repeated condition");
    b.tiles[17].unit->strength = 9;
    const auto changed = project(f);
    expect(changed.updated_contacts.at(f.intent.defender).strength == 9 &&
               changed.info_set_hash != initial.info_set_hash &&
               changed.updated_sector_posture_priors != initial.updated_sector_posture_priors,
           "later authorized evidence lost");
    expect(n.sector_posture_prior == prior, "query committed its own output");
}

void swept() {
    if (!CandidateDecision::built) return;
    Fixture f;
    const CandidateDecision scope(0, true);
    auto& n = f.g.position.countries.at(0);
    const auto baseline = project(f);
    // A stale stationary contact at an inspected empty location cannot
    // keep biasing the other fronts once all its support was removed.
    expect(f.vis[9] && !f.g.position.tiles[9].unit, "visible empty site");
    TheaterContact last{};
    last.owner = 1;
    last.strength = 100;
    last.last_tile = 9;
    last.category = static_cast<std::int8_t>(ArmyCategory::fort);
    const auto id = allocate_unit_identity(f.g.position);
    n.observed_contacts[id] = last;
    const auto trimmed = project(f);
    expect(!trimmed.updated_contacts.contains(id) && n.observed_contacts.contains(id), "negative observation");
    unchanged(trimmed, baseline);
    auto shadow = f;
    shadow.g.position.tiles[34].unit->strength = 54;
    expect(!f.vis[34], "control tile not hidden");
    unchanged(project(shadow), trimmed);
}

void handover(bool instant, bool delegated) {
    if (!CandidateDecision::built) return;
    Fixture f;
    auto& b = f.g.position;
    auto& n = b.countries.at(0);
    n.turn_started = true;
    if (delegated) {
        n.ai_controlled = false;
        b.countries.at(1).ai_controlled = true;
        b.delegated_turn = true;
    }
    n.sector_posture_prior[0] = {100, 200, 400, 200, 100};
    const auto prior = n.sector_posture_prior;
    // Empty command set, reviewed without seizing the player sector.
    n.front.reviewed_round = f.g.battle.round;
    // No other command is affordable and the turn must close.
    for (int u : {3, 15, 16}) {
        auto& v = *b.tiles.at(u).unit;
        v.movement = 0;
        v.attack_blocked = true;
    }
    const CandidateDecision scope(0, true);
    const auto end = project(f);
    expect(end.updated_sector_posture_priors != prior, "uninformative last sight");
    auto restored = cold(f.g, f.defs);
    const auto start = f.g;
    const auto first = tick(f.g, f.defs, instant);
    expect(first.status == AiTickStatus::country_advanced, "no handover");
    const auto& saved = f.g.position.countries.at(0);
    expect(saved.sector_posture_prior == end.updated_sector_posture_priors &&
               saved.observed_contacts == end.updated_contacts, "wrong boundary observation");
    expect(tick(restored, f.defs, instant).status == first.status && restored == f.g, "cold exit");
    (void)cold(f.g, f.defs);
    auto invalid = start;
    invalid.position.countries[3].ai_controlled = true;
    auto snapshot = invalid;
    bool threw = false;
    try { (void)tick(invalid, f.defs, instant); } catch (const std::invalid_argument&) { threw = true; }
    expect(threw && invalid == snapshot, "failed handover published a partial observation");
}
} // namespace

int main() try {
    consistent(false, false);
    consistent(true, false);
    consistent(true, true);
    swept();
    for (bool instant : {false, true})
        for (bool delegated : {false, true}) handover(instant, delegated);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
