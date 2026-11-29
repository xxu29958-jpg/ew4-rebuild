#include "stage0b_trace.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_diplomacy.hpp"
#include <algorithm>
#include <stdexcept>

namespace ew4::tools {
using namespace rules;
namespace {
void open_table(std::ofstream& out, const std::filesystem::path& path, std::string_view header) {
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(path);
    out << header << '\n';
}
struct Legal {
    std::vector<int> moves, attacks;
    bool wait = false;
    std::size_t size() const { return moves.size() + attacks.size() + (wait ? 1 : 0); }
};
// Immediate, observer-visible unit orders, before solver ranking or a second ply.
Legal legal(const CombatSnapshot& board, const CombatDefinitions& defs, int country, int source,
            std::span<const std::uint8_t> visible) {
    Legal set;
    if (source < 0 || !commands_unit(board, country, source)) return set;
    const auto& unit = *board.tiles.at(source).unit;
    set.wait = unit.behavior == 0 || unit.behavior == 2 || unit.behavior == 3;
    if (unit.movement > 0 && unit.morale != -3 && unit.behavior >= 0 && unit.behavior <= 2) {
        for (int tile : query_movement(board, defs, source, {country, true, -1, visible}).destinations)
            if (tile != source && board.tiles[tile].active && !board.tiles[tile].unit) set.moves.push_back(tile);
    }
    for (int tile : attack_targets(board, defs, source, visible))
        if (board.tiles[tile].active) set.attacks.push_back(tile);
    return set;
}
template<class T> void list(std::ostream& out, const T& values) {
    bool first = true;
    for (auto value : values) { if (!first) out << ','; out << value; first = false; }
}
std::uint64_t identity(const CombatSnapshot& board, int tile) {
    return tile >= 0 && board.tiles.at(tile).unit ? board.tiles[tile].unit->identity : 0;
}
int known_owner(const CombatSnapshot& b, int tile, std::span<const std::uint8_t> visible = {}) {
    if (tile < 0) return -1;
    const auto& cell = b.tiles.at(tile);
    if (b.city_industry && cell.terrain_id == 1 && !is_tile_directly_visible(b,visible,tile)) return -2;
    return cell.country.value_or(-1);
}
bool bound(const TheaterDirective* dir, std::uint64_t id) {
    return dir && id && std::find(dir->assigned_reserves.begin(), dir->assigned_reserves.end(), id) != dir->assigned_reserves.end();
}
}
Stage0bTrace::Stage0bTrace(const std::filesystem::path& dir) {
    if (decision_observer || !std::filesystem::create_directory(dir)) throw std::runtime_error("Trace needs a fresh directory");
    open_table(operators_,dir/"operators.tsv","step\tround\tseat\tevent\tvalue");
    open_table(choices_,dir/"opportunities.tsv",
        "step\tround\tseat\tordinal\torder_source\tsector\tmission\ttarget_tile\tissued_round\tcommitted_round\treserve_bound\tlead_reserve_bound"
        "\tanchor_tile\tanchor_unit_id\tchosen_lead_tile\tlead_unit_id\tplanner_owner\toep_gate\tplan_kind\tintermediate\tdestination"
        "\tlegal_action_count\twait\tmove_tiles\tattack_tiles\tanchor_legal_count\tanchor_wait\tanchor_moves\tanchor_attacks\toep_portfolio\trelief_move_tiles"
        "\tvis_key\tinfo_set_hash\tcontact_snapshot\torder_tile_owner\tcommitted\tdisposition");
    open_table(actions_,dir/"actions.tsv","step\tcommand_id\tround\tseat\tplan_step\tordinal\tkind\tactor_unit_id\tfrom_tile\tto_tile\ttarget_unit_id"
        "\tattacker_hp_before\tdefender_hp_before\tdefender_morale_before\tcity_durability_before\tcity_level_before\tinst_present_before\tinst_durability_before\ttile_owner_before");
    open_table(settlements_,dir/"settlements.tsv","step\tcommand_id\tapplied\tactor_hp_after\tdefender_hp_after\thp_delta\tattacker_hp_delta"
        "\tcounterattack_hp_loss\trolled_counter_damage\tdefender_cleared\tcity_durability_after\tcity_level_after\tcity_durability_delta"
        "\tinst_present_after\tinst_durability_after\tinst_durability_delta\ttile_captured\towner_after");
    open_table(intel_,dir/"contacts.tsv","snapshot\tstep\tround\tseat\tcount\tcontacts_id_owner_tile_hp_round_category_move_transport_prevTile_prevHP_prevRound_minR_maxR");
    open_table(reviews_,dir/"reviews.tsv","step\tround\tseat\tcandidate\tinfo_set_hash\tcontacts\tsector\tsupply_health\tenemy_threat\tobserved_enemies\tkey_city\tkey_city_owner"
        "\tsuggested_target\tchosen_mission\tchosen_target\tchosen_target_owner\treserves");
    open_table(fronts_,dir/"front-intel.tsv","step\tround\tseat\tprior_mission\tprior_target\tmission\ttile\towner\tscore\town\tenemy\tproximity\tin_range\tbelief_hash\tcontact_snapshot");
    decision_observer = this;
}
Stage0bTrace::~Stage0bTrace() { decision_observer = nullptr; }
void Stage0bTrace::step(int number, int round, int seat, const AiExecutionState& ai) {
    step_ = number; round_ = round; seat_ = seat; ordinal_ = 0;
    origin_ = ai.submitted ? submitted_ : (ai.followup ? followup_ : Key{});
}
int Stage0bTrace::contacts(int seat, const std::map<std::uint64_t, TheaterContact>& set) {
    if (contact_ids_.contains(seat) && contact_sets_[seat] == set) return contact_ids_[seat];
    const int id = ++next_contacts_;
    contact_sets_[seat] = set;
    contact_ids_[seat] = id;
    intel_ << id << '\t' << step_ << '\t' << round_ << '\t' << seat << '\t' << set.size() << '\t';
    for (const auto& [unit,c] : set)
        intel_ << unit << ':' << c.owner << ':' << c.last_tile << ':' << c.strength << ':' << c.seen_round
               << ':' << int(c.category) << ':' << int(c.movement) << ':' << c.transported << ':' << c.prev_tile
               << ':' << c.prev_strength << ':' << c.prev_seen_round << ':' << c.min_range << ':' << c.max_range << ',';
    intel_ << '\n';
    return id;
}
void Stage0bTrace::front_candidate(const CombatSnapshot& b, int seat, const FrontOrder& prior,
                                    const TheaterBeliefState* belief, std::span<const std::uint8_t> visible,
                                    FrontMission mission, int tile, int score,
                                    int own, int enemy, int proximity, bool within) {
    fronts_ << step_ << '\t' << round_ << '\t' << seat << '\t' << int(prior.mission) << '\t' << prior.target
            << '\t' << int(mission) << '\t' << tile << '\t' << known_owner(b,tile,visible)
            << '\t' << score << '\t' << own << '\t' << enemy << '\t' << proximity << '\t' << within << '\t';
    if (belief) fronts_ << belief->info_set_hash;
    fronts_ << '\t' << (belief ? contacts(seat,b.countries.at(seat).observed_contacts) : -1) << '\n';
}
void Stage0bTrace::operator_event(int country, std::string_view event, std::int64_t value) {
    operators_ << step_ << '\t' << round_ << '\t' << country << '\t' << event << '\t' << value << '\n';
}
void Stage0bTrace::oep_candidate(int landing, int target, bool wait, bool conditional) {
    if (!portfolio_.empty()) portfolio_ += ',';
    portfolio_ += wait ? "wait" : std::to_string(landing) + "/" + std::to_string(target) + (conditional ? "?" : "");
}
void Stage0bTrace::opportunity(const CombatSnapshot& b, const CombatDefinitions& defs, int seat,
                              const PlanObservation& o, const std::optional<AiPlan>& p) {
    if (pending_choice_) throw std::logic_error("Missing planning disposition");
    origin_ = {step_, ordinal_++};
    operator_event(seat, "effective_mask", defs.ai_ablation.operator_trial.effective(seat));
    const auto& nation = b.countries.at(seat);
    const bool unit_choice = p && std::string_view(o.planner_owner) != "production_or_macro";
    const int lead = unit_choice ? p->source : -1;
    const int anchor = o.anchor >= 0 ? o.anchor : lead;
    const auto& order = o.order;
    const auto dir = order && o.sector_directive ? nation.theater_directives.find(order->sector) : nation.theater_directives.end();
    const auto* directive = dir == nation.theater_directives.end() ? nullptr : &dir->second;
    const auto reserve = [&](int tile) {
        const auto id = identity(b,tile);
        return bound(directive,id) || (order && id && order->reserve_unit == id);
    };
    auto a = legal(b,defs,seat,lead,o.visible);
    // A wounded standing garrison can rotate to shelter even when its routine unit order forbids a march.
    const bool relief = p && std::string_view(o.planner_owner) == "besieged_relief";
    if (relief) {
        for (int tile : relief_moves_)
            if (std::find(a.moves.begin(),a.moves.end(),tile) == a.moves.end()) a.moves.push_back(tile);
    }
    const auto other = anchor == lead ? a : legal(b,defs,seat,anchor,o.visible);
    choices_ << step_ << '\t' << round_ << '\t' << seat << '\t' << origin_.ordinal << '\t' << o.source
             << '\t' << (order ? order->sector : -1) << '\t' << (order ? int(order->mission) : -1)
             << '\t' << (order ? order->target : -1) << '\t' << (order ? order->issued_round : -1)
             << '\t' << (directive ? directive->committed_round : -1) << '\t' << reserve(anchor) << '\t' << reserve(lead)
             << '\t' << anchor << '\t' << identity(b,anchor) << '\t' << lead << '\t' << identity(b,lead)
             << '\t' << (p ? o.planner_owner : "none") << '\t' << (bypassed_ ? "a3n_routine_skip" : "-")
             << '\t' << (p ? int(p->kind) : -1) << '\t' << (p ? p->intermediate : -1) << '\t' << (p ? p->destination : -1)
             << '\t' << (unit_choice ? int(a.size()) : -1) << '\t' << a.wait << '\t';
    list(choices_,a.moves); choices_ << '\t'; list(choices_,a.attacks);
    choices_ << '\t' << (anchor >= 0 ? int(other.size()) : -1) << '\t' << other.wait << '\t';
    list(choices_,other.moves); choices_ << '\t'; list(choices_,other.attacks);
    choices_ << '\t' << portfolio_ << '\t';
    if (relief) list(choices_,relief_moves_);
    choices_ << '\t' << o.vis_key << '\t';
    if (o.info_set_hash) choices_ << *o.info_set_hash;
    choices_ << '\t' << (o.info_set_hash ? contacts(seat,nation.observed_contacts) : -1) << '\t'
             << (order ? known_owner(b,order->target,o.visible) : -1);
    portfolio_.clear(); relief_moves_.clear(); bypassed_ = false; pending_choice_ = true;
    if (!p) finish_choice(false,"no_plan");
}
void Stage0bTrace::finish_choice(bool committed, std::string_view disposition) {
    if (!pending_choice_) return;
    choices_ << '\t' << committed << '\t' << disposition << '\n';
    pending_choice_ = false;
}
void Stage0bTrace::ai_tick(const AiTickResult& tick, const AiExecutionState& remaining) {
    if (remaining.submitted) submitted_ = origin_;
    if (tick.plan && remaining.followup) followup_ = origin_;
    finish_choice(true,tick.status == AiTickStatus::waited ? "ai_wait_applied" :
                       tick.status == AiTickStatus::submitted ? "ai_submitted" :
                       tick.status == AiTickStatus::followup_scheduled ? "followup_scheduled" : "ai_executed");
}
void Stage0bTrace::national_review(const JointDecisionTrace& t, const CombatSnapshot& b) {
    if (t.country < 0) return;
    const auto& dirs = b.countries.at(t.country).theater_directives;
    const int snapshot = contacts(t.country,t.contacts);
    const auto owner = [&](int tile) { return known_owner(b,tile); };
    for (const auto& s : t.summaries) {
        const auto it = dirs.find(s.sector);
        const auto* d = it == dirs.end() ? nullptr : &it->second;
        reviews_ << step_ << '\t' << t.round << '\t' << t.country << '\t' << t.chosen_candidate_id << '\t' << t.info_set_hash
                 << '\t' << snapshot << '\t' << s.sector << '\t' << s.supply_health << '\t' << s.enemy_threat
                 << '\t' << s.observed_enemy_units << '\t' << s.key_city << '\t' << owner(s.key_city) << '\t' << s.target_tile
                 << '\t' << (d ? int(d->mission) : -1) << '\t' << (d ? d->target : -1) << '\t' << (d ? owner(d->target) : -1) << '\t';
        if (d) list(reviews_,d->assigned_reserves);
        reviews_ << '\n';
    }
}
Stage0bTrace::Tile::Tile(const CombatTileSnapshot& t) {
    if (t.unit) { id = t.unit->identity; hp = t.unit->strength; morale = t.unit->morale; }
    if (t.construction) { city = t.construction->durability; level = t.construction->level; }
    if (t.installation) { inst = *t.installation; durability = t.installation_durability; }
    owner = t.country.value_or(-1);
}
void Stage0bTrace::before_action(const CombatSnapshot& b, int seat, std::string_view kind, int from, int to) {
    from_ = from; to_ = to;
    actor_ = Tile(b.tiles.at(from)); target_ = Tile(b.tiles.at(to));
    actions_ << step_ << '\t' << step_ << ".0\t" << round_ << '\t' << seat << '\t' << origin_.step << '\t' << origin_.ordinal
             << '\t' << kind << '\t' << actor_.id << '\t' << from << '\t' << to << '\t' << target_.id << '\t' << actor_.hp
             << '\t' << target_.hp << '\t' << target_.morale << '\t' << target_.city << '\t' << target_.level
             << '\t' << (target_.inst >= 0) << '\t' << target_.durability << '\t' << target_.owner << '\n';
}
void Stage0bTrace::after_action(const CombatSnapshot& b, bool applied, const AttackResult* attack) {
    const Tile post(b.tiles.at(to_)), origin(b.tiles.at(from_));
    const int actor_hp = origin.id == actor_.id ? origin.hp : (post.id == actor_.id ? post.hp : 0);
    const int target_hp = target_.id == 0 ? -1 : (post.id == target_.id ? post.hp : 0);
    const int rolled = attack ? attack->main_damage.damage_to_attacker : 0;
    settlements_ << step_ << '\t' << step_ << ".0\t" << applied << '\t' << actor_hp << '\t' << target_hp << '\t';
    if (target_.id) settlements_ << target_hp - target_.hp;
    settlements_ << '\t' << actor_hp - actor_.hp << '\t' << std::clamp(rolled,0,std::max(0,actor_.hp))
                 << '\t' << rolled << '\t' << (target_.id && target_hp == 0) << '\t' << post.city << '\t' << post.level << '\t';
    if (target_.city >= 0) settlements_ << std::max(0,post.city) - target_.city;
    settlements_ << '\t' << (post.inst >= 0) << '\t' << post.durability << '\t';
    if (target_.inst >= 0) settlements_ << std::max(0,post.durability) - target_.durability;
    settlements_ << '\t' << (target_.owner != post.owner) << '\t' << post.owner << '\n';
}
} // namespace ew4::tools
