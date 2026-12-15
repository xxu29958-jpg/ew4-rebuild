// Bounded continuation from existing handoffs. No proposal injection here.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include <optional>

namespace {
std::string key;
int slot, tick;
template<class... T>
void event(const char* kind, const T&... args) {
    std::cout << kind << '\t' << key << '\t' << slot << '\t' << tick;
    ((std::cout << '\t' << args), ...);
    std::cout << '\n';
}
void check(bool pass, const char* why) {
    if (!pass) throw std::logic_error(key + "@" + std::to_string(slot) + ": " + why);
}

struct Comparison {
    std::string name;
    std::optional<runtime::GameState> reference;
    void measure(const runtime::GameState& g, int owner, const char* stage) {
        if (name != key) {
            name = key;
            reference = g;
        }
        auto copy = g;
        const bool equal = copy == *reference;
        // Normalize only a detached comparison copy. The live directives
        // remain available to later commitments, guards and replanning.
        copy.position.countries.at(owner).theater_directives =
            reference->position.countries.at(owner).theater_directives;
        const bool same = copy == *reference;
        const auto& next = reference->position.countries.at(owner).front;
        auto& other = copy.position.countries.at(owner).front;
        other.reserve_city = next.reserve_city;
        other.reserve_unit = next.reserve_unit;
        event(stage, equal, same, copy == *reference, g.position.tiles == reference->position.tiles,
              digest(random_state(g)));
    }
};
}

int main(int argc, char** argv) try {
    if (argc != 2 || !SetThreadAffinityMask(GetCurrentThread(), 1)) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_file_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto cid = read_file_text(assets / "content-id.txt");
    std::string path, hash;
    Comparison initial, final;
    int owner, round, site;
    std::uint64_t uid;
    while (std::cin >> key >> slot >> owner >> round >> uid >> site >> hash >> std::ws &&
           std::getline(std::cin, path)) {
        tick = 0;
        const auto bytes = tools::read_file(fs::path(path));
        check(sha(bytes) == hash, "wrong handoff");
        const auto saved = persistence::decode_game_save(bytes, cid, defs);
        auto g = saved.state;
        auto& b = g.position;
        check(!g.ai.submitted && g.battle.round >= round, "pending action");
        initial.measure(g, owner, "I");
        int episodes = 0, issued = 0, paid = 0, count = 0, reviews = 0;
        const auto where = [&]() {
            for (int id : formation_tiles(b, owner))
                if (b.tiles.at(id).unit && b.tiles.at(id).unit->identity == uid) return id;
            return -1;
        };
        std::string why;
        bool starting = true;
        while (true) {
            if (g.battle.player_won) { why = "terminal"; break; }
            const int seat = g.turn.current_country;
            const int turn = g.battle.round;
            if (!computer_turn(b, seat)) { why = "player"; break; }
            if (turn > round + 1 || (turn != round && seat > owner)) { why = "passed"; break; }
            check(++tick < 24000, "excess ticks");
            if (g.turn.prompt == TurnPrompt::none) (void)runtime::present_country_elimination(g);
            if (g.turn.prompt != TurnPrompt::none) {
                const auto p = g.turn.prompt;
                check(p == TurnPrompt::country_eliminated || p == TurnPrompt::dialogue ||
                      p == TurnPrompt::commander_quote || p == TurnPrompt::round_notice, "unknown prompt");
                event("M", turn, seat, int(p));
                acknowledge_turn_prompt(b, defs, g.battle, g.turn, g.battle_random);
                continue;
            }
            if (starting) {
                ++episodes;
                event("B", turn, seat, where(), at(b,defs,site).host, at(b,defs,site).owner,
                      b.delegated_turn, b.countries.at(seat).name);
                starting = false;
            }
            const auto pending = g.ai.submitted;
            const auto from = at(b, defs, pending ? pending->source : -1);
            const auto dest = at(b, defs, pending ? pending->target : -1);
            const auto rng = random_state(g);
            const auto previous = b.countries.at(seat).resources;
            Record52 log;
            decision_observer = &log;
            const auto result = runtime::advance_computer_play(g, defs, AiPolicy::enhanced);
            decision_observer = nullptr;
            if (log.review) {
                const auto& actor = b.countries.at(seat);
                const auto& f = actor.front;
                int sector = -1, mission = -1, target = -1;
                if (owner == seat) for (const auto& [s,d] : actor.theater_directives) {
                    if (std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), uid)
                        != d.assigned_reserves.end()) {
                        sector = s; mission = int(d.mission); target = d.target;
                    }
                }
                event("N", turn, seat, f.sector, int(f.mission), f.target, sector, mission, target, log.nodes);
                check(log.review == 1 && log.nodes >= 0 && log.nodes <= 96, "budget drift");
                paid += log.nodes;
                ++reviews;
            }
            if (!result.action) {
                check(!pending, "missing receipt");
                if (g.ai.submitted) {
                    ++issued;
                    check(g.ai.submitted->country == seat, "request authority");
                }
                if (seat == owner && result.plan && at(b, defs, result.plan->source).id == uid)
                    event("P", turn, seat, log.section, log.task, log.target, int(result.plan->kind),
                          g.ai.submitted ? int(g.ai.submitted->kind) : -1, log.t.outcome);
            } else {
                const auto& r = *result.action;
                check(pending && r.command == *pending && r.command.country == seat, "command mismatch");
                check(accepted(r), "rejected command");
                const auto& cmd = r.command;
                const auto after = at(b, defs, cmd.target);
                const auto cash = b.countries.at(seat).resources;
                int mine = 0, theirs = 0, side = 0, area = 0;
                if (const auto* hit = std::get_if<AttackResult>(&r.action)) {
                    check(hit->damage_steps.size() >= 2 && from.owner == seat && dest.id, "missing battle actors");
                    mine = std::min(from.hp, hit->damage_steps[0].damage);
                    theirs = std::min(dest.hp, hit->damage_steps[1].damage);
                    side = hit->side_damage;
                }
                if (const auto* move = std::get_if<MovementResult>(&r.action)) {
                    for (const auto& x : move->territory_changes)
                        area += x.before != seat && x.after == seat &&
                                (b.tiles.at(x.tile).terrain_id != 1 || b.tiles.at(x.tile).construction);
                }
                event("A", turn, seat, int(cmd.kind), cmd.source, cmd.target, cmd.card,
                      from.id, dest.id, dest.owner, dest.host, after.id, after.owner, after.host,
                      mine, theirs, side, area, previous.money-cash.money, previous.industry-cash.industry,
                      previous.food-cash.food, rng == random_state(g));
                ++count;
            }
            if (result.status == AiTickStatus::country_advanced) {
                starting = true;
                if (seat == owner) { why = "returned"; break; }
            }
        }
        check(count == issued && !g.ai.submitted, "incomplete ledger");
        final.measure(g, owner, "E");
        const auto& account = b.countries.at(owner).resources;
        const auto bytes2 = persistence::encode_game_save(g, saved.generation, defs, saved.viewport);
        check(persistence::decode_game_save(bytes2, cid, defs).state == g, "roundtrip");
        event("F", why, g.battle.round, g.turn.current_country, episodes, count, reviews, paid,
              where(), at(b,defs,site).host, at(b,defs,site).owner,
              account.money, account.industry, account.food, sha(bytes2));
        std::cout.flush();
        check(bool(std::cout), "stream");
    }
    return std::cin.eof() ? 0 : 2;
} catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
