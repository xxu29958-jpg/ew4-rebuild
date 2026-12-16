// Live first planning tick, on isolated V29 copies only. Compare the
// delivered national observation with what its downstream consumer sees.
#define main unused_observer52
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_plan.hpp"
#include "rules/theater_commitment.hpp"

namespace {
using namespace ew4::rules::theater_joint_detail;
void check(bool ok, const char* what) {
    if (!ok) throw std::logic_error(what);
}

template<class... T>
void row(T... fields) {
    std::size_t count = 0;
    ((std::cout << (count++ ? "\t" : "") << fields), ...);
    std::cout << '\n';
}

struct Monitor final : DecisionObserver {
    const CombatDefinitions* defs{};
    const BattleRulesContext* battle{};
    int reviews{}, calls{}, actual{}, matched{};
    JointDecisionTrace decision;
    TheaterBeliefState after;
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void national_review(const JointDecisionTrace& t, const CombatSnapshot& b) override {
        decision = t;
        check(++reviews == 1 && t.nodes_evaluated <= 96 && CandidateDecision::active(t.country), "review");
        const auto& n = b.countries.at(t.country);
        check(n.observed_contacts == t.contacts && n.sector_posture_prior == t.sector_posture_priors, "transfer");
        after = build_theater_belief_state(b, *defs, *battle, t.country, compute_theater_visibility(b, *defs, t.country));
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_candidate(int, int, bool, bool) override {}
    void opportunity(const CombatSnapshot&, const CombatDefinitions&, int country, const PlanObservation& p,
                     const std::optional<AiPlan>&) override {
        ++calls;
        if (!p.info_set_hash) return;
        ++actual;
        const auto* cache = last_ai_plan_cached_belief();
        if (cache && cache->country == country && cache->round == battle->round &&
            cache->info_set_hash == *p.info_set_hash &&
            cache->updated_sector_posture_priors == after.updated_sector_posture_priors &&
            cache->sector_beliefs == after.sector_beliefs) ++matched;
    }
    void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
    void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
};

struct Observed {
    TheaterBeliefState entry;
    JointDecisionTrace trace;
    std::string action, rng;
};

std::array<int, 6> difference(const TheaterBeliefState& a, const TheaterBeliefState& b) {
    check(a.sector_beliefs.size() == b.sector_beliefs.size(), "sectors");
    std::array<int, 6> result{};
    for (std::size_t i = 0; i < a.sector_beliefs.size(); ++i) {
        const auto& l = a.sector_beliefs[i];
        const auto& r = b.sector_beliefs[i];
        result[0] += l.posture.prob_permille != r.posture.prob_permille;
        result[1] += l.posture.map_posture != r.posture.map_posture;
        result[2] += l.expected_hidden_strength != r.expected_hidden_strength;
        result[3] += l.recon_uncertainty != r.recon_uncertainty;
        int distance = 0;
        for (int j = 0; j < 5; ++j)
            distance += std::abs(l.posture.prob_permille[j] - r.posture.prob_permille[j]);
        result[4] = std::max(result[4], distance/2);
        result[5] += l.posture.entropy_milli != r.posture.entropy_milli;
    }
    return result;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 3 || !SetThreadAffinityMask(GetCurrentThread(), 1)) return 2;
    const fs::path assets = argv[1], folder = argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d = content::read_combat_catalog(file).definitions;
    const auto cid = read_file_text(assets/"content-id.txt");
    std::string key, path, hash;
    unsigned variants;
    while (std::cin >> key >> path >> hash >> variants) {
        const auto bytes = tools::read_file(folder/path);
        check(sha(bytes) == hash, "input");
        const auto orig = persistence::decode_game_save(bytes, cid, d);
        const auto& initial = orig.state;
        const int seat = initial.turn.current_country;
        const auto& orig_n = initial.position.countries.at(seat);
        check(!initial.ai.submitted && !initial.battle.player_won && initial.turn.prompt == TurnPrompt::none &&
              orig.format_version == 29 && computer_turn(initial.position, seat), "authority");
        check(!initial.ai.followup && candidate_theater_policy(initial.position, initial.battle, AiPolicy::enhanced), "policy");
        const auto vis = compute_theater_visibility(initial.position, d, seat);
        check(sha(persistence::encode_game_save(initial, orig.generation, d, orig.viewport)) == hash, "canonical");
        row("I", key, seat, initial.battle.round, orig_n.name, initial.position.delegated_turn,
            orig_n.observed_contacts.size(), orig_n.sector_posture_prior.size(), digest(random_state(initial)));
        Observed control;
        for (unsigned arm = 0; arm <= 3; ++arm) {
            if (arm && !(variants & (1U << arm))) continue;
            if ((arm & 1) && orig_n.sector_posture_prior.empty()) continue;
            if ((arm & 2) && orig_n.observed_contacts.empty()) continue;
            auto state = initial;
            auto& nation = state.position.countries.at(seat);
            if (arm & 1) nation.sector_posture_prior.clear();
            if (arm & 2) nation.observed_contacts.clear();
            check(compute_theater_visibility(state.position, d, seat) == vis, "observer changed");
            Observed current;
            {
                const CandidateDecision scope(seat, true);
                check(d.ai_ablation.operator_trial.effective(seat) == 3, "operator mode");
                current.entry = build_theater_belief_state(state.position, d, state.battle, seat, vis);
            }
            const auto& entry = current.entry;
            Monitor m;
            m.defs = &d;
            m.battle = &initial.battle;
            decision_observer = &m;
            const auto hit = runtime::advance_computer_play(state, d, AiPolicy::enhanced);
            decision_observer = nullptr;
            current.trace = std::move(m.decision);
            const auto& t = current.trace;
            check(m.reviews == 1 && t.contacts == entry.updated_contacts &&
                  t.sector_posture_priors == entry.updated_sector_posture_priors && t.info_set_hash == entry.info_set_hash,
                  "mismatched entry observation");
            std::ostringstream command;
            if (state.ai.submitted) {
                const auto& c = *state.ai.submitted;
                check(c.country == seat, "command authority");
                command << int(c.kind) << ',' << c.source << ',' << c.target << ',' << c.card << ',' << c.offer;
            } else if (hit.plan) {
                command << 'p' << int(hit.plan->kind) << ',' << hit.plan->source << ',' << hit.plan->intermediate
                        << ',' << hit.plan->destination << ',' << hit.plan->card;
            } else command << 's' << int(hit.status);
            current.action = command.str();
            current.rng = digest(random_state(state));
            auto diff = difference(entry, m.after);
            row("H", key, arm, t.nodes_evaluated, t.candidates.size(), t.chosen_candidate_id,
                t.chosen() ? t.chosen()->label : "-", entry.sector_beliefs.size(), diff[0], diff[1], diff[2], diff[3],
                diff[4], diff[5], entry.info_set_hash == m.after.info_set_hash,
                entry.enemy_sample_seed == m.after.enemy_sample_seed, entry.updated_contacts == m.after.updated_contacts,
                m.calls, m.actual, m.matched, current.action, current.rng);
            if (!arm) {
                control = std::move(current);
                continue;
            }
            diff = difference(control.entry, entry);
            const auto& base = control.trace;
            const bool same = t.chosen() && base.chosen() ?
                commitment_signature(*t.chosen()) == commitment_signature(*base.chosen()) : !t.chosen() && !base.chosen();
            bool menu = t.candidates.size() == base.candidates.size();
            int values = 0;
            if (menu) for (std::size_t i = 0; i < t.candidates.size(); ++i) {
                const auto& x = t.candidates[i];
                const auto& y = base.candidates[i];
                menu &= commitment_signature(x) == commitment_signature(y);
                values += x.total_score != y.total_score;
            }
            row("D", key, arm, diff[0], diff[1], diff[2], diff[3], diff[4], diff[5],
                entry.info_set_hash == control.entry.info_set_hash,
                entry.enemy_sample_seed == control.entry.enemy_sample_seed, menu, menu ? values : -1,
                same, current.action == control.action, current.rng == control.rng);
        }
        std::cout.flush();
        check(bool(std::cout), "output");
    }
    return std::cin.eof() ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
