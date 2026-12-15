// Use the original root for natural decisions and archived ordered plans for conditional subsets.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_forward_model.hpp"
#include <bit>

using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;
struct Record {
    std::ostringstream data;
    template<class... T> void part(const T&... x) { ((data<<x<<','),...); data<<'|'; }
    void real(double x) { part(std::bit_cast<std::uint64_t>(x)); }
    std::string hash() const { return digest(data.str()); }
};
#include "dump145.hpp"

static JointCandidate read_plan() {
    JointCandidate c;
    std::string expected;
    int n{};
    std::cin >> c.id >> expected >> n;
    if (n < 1 || n > 256) throw std::logic_error("unavailable directive count");
    for (int i = 0; i < n; ++i) {
        auto& a = c.directives.emplace_back();
        int m{}, size{}, rows{};
        std::cin >> a.sector >> m >> a.target >> a.priority >> a.budget_floor.money
                 >> a.budget_floor.industry >> a.budget_floor.food >> a.committed_round
                 >> a.reviewed_round >> a.lead_commander_id >> size >> rows;
        if (!std::cin || size < 0 || rows < 0 || size > 1024 || rows > 1024)
            throw std::logic_error("invalid orders");
        a.mission = static_cast<FrontMission>(m);
        for (int j = 0; j < size; ++j) std::cin >> a.assigned_reserves.emplace_back();
        for (int j = 0; j < rows; ++j) {
            std::uint64_t id{};
            int tile{};
            std::cin >> id >> tile;
            a.reserve_departures.emplace(id, tile);
        }
    }
    int widen{}, has{};
    std::cin >> widen >> has;
    c.from_widening = widen != 0;
    if (has) {
        auto& u = c.surge.emplace();
        std::cin >> u.country >> u.round >> u.sector >> u.target >> u.approach
                 >> u.defender >> u.vanguard >> u.reserve >> u.prep;
    }
    if (!std::cin || audit145::commitment(c) != expected) throw std::logic_error("wrong plan");
    return c;
}

// Observation is confined to this executable. The ordinary library and both
// games remain untouched. Use the search event customization point before
// instantiating the 1805 adapter in this translation unit.
#include <deque>

namespace observation {
struct Log {
    std::vector<ew4::search::TreeVisit> visits;
    std::vector<ew4::search::Trial> events;
    std::vector<ew4::search::Panel> panels;
};
std::deque<Log> pending;
} // namespace observation

namespace ew4::search {
void record_event(rules::JointDecisionTrace&, const Trial& t) {
    if (t.phase == Phase::screen && !t.before) {
        observation::pending.emplace_back();
    }
    observation::pending.back().events.push_back(t);
}
void record_event(rules::JointDecisionTrace&, const Panel& p) {
    observation::pending.back().panels.push_back(p);
}
void record_event(rules::JointDecisionTrace&, const TreeVisit& v) {
    observation::pending.back().visits.push_back(v);
}

} // namespace ew4::search
#include "rules/theater_ismcts.cpp"

static void check(bool ok) {
    if (!ok) throw std::logic_error("portfolio contract");
}

static void emit(const JointDecisionTrace& t, const JointDecisionTrace& original,
                 const std::string& name, unsigned mask, int arm) {
    check(t.info_set_hash == original.info_set_hash && t.chosen() && t.nodes_evaluated <= 96);
    int sum = 0;
    std::ostringstream rows;
    for (const auto& c : t.candidates) {
        if (!c.feasible) { check(c.nodes_evaluated == 0); continue; }
        const auto same = [&](const auto& old) {
            return old.feasible && old.directives == c.directives && old.surge == c.surge;
        };
        check(c.feasible && std::count_if(original.candidates.begin(), original.candidates.end(), same) == 1);
        const auto& before = *std::find_if(original.candidates.begin(), original.candidates.end(), same);
        check(before.from_widening == c.from_widening);
        rows << '\t' << before.id << ',' << (c.surge ? 'U' : c.from_widening ? 'W' : 'P')
             << ',' << c.nodes_evaluated << ',' << c.root_visits << ',' << c.allocator_stage_reached
             << ',' << c.search_horizon << ',' << c.total_score << ',' << (&c == t.chosen());
        sum += c.nodes_evaluated;
    }
    check(sum == t.nodes_evaluated);
    auto& q = observation::pending;
    check(!q.empty() && sum == t.screen_nodes_spent + t.contender_nodes_spent + t.final_nodes_spent);
    const auto& log = q.front();
    std::cout << "T\t" << name << '\t' << t.info_set_hash << '\t' << t.country << '\t' << mask << '\t' << arm
              << '\t' << t.adjudication_mode << '\t' << t.nodes_evaluated << '\t' << t.screen_nodes_spent
              << '\t' << t.contender_nodes_spent << '\t' << t.final_nodes_spent << '\t' << t.adjudication_panel_draws
              << '\t' << t.adjudication_finalists << rows.str() << '\n';
    int cursor = 0;
    for (const auto& e : log.events) {
        check(e.before == cursor && e.after >= cursor && e.after <= e.limit && e.limit <= 96);
        check(e.candidate >= 0 && static_cast<std::size_t>(e.candidate) < t.candidates.size());
        std::cout << "E\t" << int(e.phase) << '\t' << e.candidate << '\t' << e.draw << '\t' << e.before
                  << '\t' << e.after << '\t' << e.limit << '\t' << e.reused_depth << '\t' << e.value
                  << '\t' << e.complete << '\t' << e.shared_from << '\t' << e.composed_leaves << '\n';
        cursor = e.after;
    }
    check(cursor == sum);
    for (const auto& p : log.panels)
        std::cout << "P\t" << int(p.phase) << '\t' << p.draw << '\t' << p.size << '\t' << p.complete << '\n';
    for (const auto& v : log.visits) {
        audit145::emit(std::cout, v);
#ifdef EW4_EXTENSION_TRACE
        std::cout << "X\t" << v.extension << '\t' << v.pending_layer << '\n';
#endif
    }
    q.pop_front();
}

int main(int argc, char** argv) try {
    if (argc != 3) return 2;
    const bool natural = std::stoi(argv[2]) == 1;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(catalog).definitions;
    const auto cid = read_file_text(assets / "content-id.txt");
    std::string hash, path;
    int j{}, n{};
    std::uint64_t info{};
    while (std::cin >> j >> hash >> info >> n >> std::ws && std::getline(std::cin, path)) {
        const auto bytes = tools::read_file(fs::path(path));
        if (sha(bytes) != hash || n < 1 || n > 32) throw std::logic_error("bad input");
        const auto g = persistence::decode_game_save(bytes, cid, d).state;
        const int seat = g.turn.current_country;
        if (g.ai.submitted || g.battle.player_won || g.turn.prompt != TurnPrompt::none ||
            !computer_turn(g.position, seat)) throw std::logic_error("not a fresh decision");
        CandidateDecision active(seat, true);
        JointDecisionTrace original;
        original.info_set_hash = info;
        if (natural) {
            auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            int count=0;
            for (const auto& c : t.candidates) if (c.feasible) {
                int id{};std::string expected;
                std::cin >> id >> expected;
                check(std::cin.good() && c.id==id && audit145::commitment(c)==expected);
                ++count;
            }
            check(count==n && t.info_set_hash==info);
            emit(t,t,std::to_string(j),0,0);
            check(observation::pending.empty());
            continue;
        }
        for (int i=0; i<n; ++i) original.candidates.emplace_back(read_plan());
        const auto key=std::to_string(j);
        std::vector<JointCandidatePool> batch;
        std::vector<std::pair<unsigned,int>> keys;
        int count{};
        std::cin>>count;
        check(count>0 && count<=1024);
        for (int index=0; index<count; ++index) {
            unsigned mask{}; int arm{};
            std::cin >> mask >> arm;
            check(mask<4096 && (std::popcount(mask)==7 || std::popcount(mask)==8) && (arm==10||arm==11));
            keys.emplace_back(mask,arm);
            auto& pool=batch.emplace_back();
            unsigned u=0;
            for (const auto& c:original.candidates) {
                if (c.surge ? arm==10 : !(mask & (1U << u++))) continue;
                pool.roots.push_back(c);
                if (!c.from_widening) ++pool.canonical_count;
            }
            check(static_cast<int>(pool.roots.size())==std::popcount(mask)+(arm==11));
        }
        const auto result=evaluate_theater_joint_batch(g.position,d,g.battle,seat,false,std::move(batch));
        check(result.preparations==1 && result.initial_world_builds==1 && result.supplied.size()==keys.size());
        for (std::size_t i=0; i<keys.size(); ++i)
            emit(result.supplied[i],original,key,keys[i].first,keys[i].second);
        check(observation::pending.empty());
    }
    return std::cin.eof() && std::cout ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
