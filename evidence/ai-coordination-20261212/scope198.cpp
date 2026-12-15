// Recover only the view and context for an archived comparison. No new search.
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
    if (!std::cin || audit145::commitment(c) != expected) throw std::logic_error("wrong plan");
    return c;
}

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(catalog).definitions;
    const auto cid = read_file_text(assets / "content-id.txt");
    std::string hash, path;
    int j{}, n{};
    std::uint64_t info{};
    while (std::cin >> j >> hash >> info >> n >> std::ws && std::getline(std::cin, path)) {
        const auto bytes = tools::read_file(fs::path(path));
        if (sha(bytes) != hash || n < 2 || n > 32) throw std::logic_error("bad input");
        const auto g = persistence::decode_game_save(bytes, cid, d).state;
        const int seat = g.turn.current_country;
        if (g.ai.submitted || g.battle.player_won || g.turn.prompt != TurnPrompt::none ||
            !computer_turn(g.position, seat)) throw std::logic_error("not a fresh decision");
        CandidateDecision active(seat, true);
        const auto& b = g.position;
        auto visible = compute_theater_visibility(b, d, seat);
        auto belief = build_theater_belief_state(b, d, g.battle, seat, visible);
        if (info != belief.info_set_hash) throw std::logic_error("different viewpoint");
        auto pool = collect_reserve_pool(b, d, seat, visible, b.countries.at(seat).theater_directives);
        ReachabilityCache reach(b, d, visible, JointSearchConfig{}.reserve_reach_turns);
        auto topology = theater_connectivity(b);
        auto sectors = build_sector_summaries(b, d, g.battle, seat, pool, visible, belief, reach, *topology);
        auto initial = build_initial_world(b, d, seat, sectors, {topology, &topology->land});
        for (const auto& st : initial.sectors) {
            if (!st.commander) throw std::logic_error("no commander context");
            std::cout << j << " S " << st.sector << ' ' << st.local_funds[0] << ' ' << st.local_funds[1]
                      << ' ' << st.commander->lead_commander_id << ' ' << st.commander->merit_recognition
                      << ' ' << st.player_owned << '\n';
        }
        std::vector<JointCandidate> read;
        for (int k = 0; k < n; ++k) {
            auto c = read_plan();
            for (const auto& p : read) {
                const auto same = same_forward_orders(initial, p.directives, c.directives);
                std::cout << j << " P " << p.id << ' ' << c.id << ' ' << same << '\n';
            }
            read.push_back(std::move(c));
        }
    }
    return std::cin.eof() && std::cout ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
