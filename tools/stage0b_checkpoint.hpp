#pragma once

#include "duel_record.hpp"
#include "file_bytes.hpp"
#include <iomanip>
#include <span>
#include <sstream>
#include <stdexcept>

namespace ew4::tools {
struct Stage0bOptions {
    std::filesystem::path trace, resume;
    std::string experiment;
    int cutoff = 0, stop = 0;
    bool checkpoints = false;
};

inline std::string random_states(const runtime::GameState& game, const rules::PlatformRandom& advisor) {
    std::ostringstream out;
    auto platform = [&](const rules::PlatformRandom& rng) {
        out << rng.state().rear;
        for (auto w : rng.state().words) out << ',' << w;
    };
    out << game.battle_random.state() << '\t';
    platform(game.platform_random);
    out << '\t' << game.strategy_random.state() << '\t';
    platform(advisor);
    return out.str();
}

inline void write_stage_checkpoint(const std::filesystem::path& dir, const runtime::GameState& game,
                                   const rules::CombatDefinitions& defs, int step, const rules::PlatformRandom& advisor,
                                   const rules::FrontOrder& order, const std::set<int>& ignored,
                                   const std::string& experiment) {
    if (!std::filesystem::create_directory(dir)) throw std::runtime_error("Checkpoint must be fresh");
    write_checkpoint(dir/"game.ew4save",game,defs);
    const auto bytes = read_file(dir/"game.ew4save");
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(dir/"duel.tsv");
    out << "duel-v2 " << step << ' ' << game.battle.round << ' ' << game.turn.current_country;
    for (auto byte : std::span(bytes).last(4)) out << ' ' << std::to_integer<unsigned>(byte);
    out << '\n' << std::quoted(experiment) << '\n' << advisor.state().rear;
    for (auto word : advisor.state().words) out << ' ' << word;
    out << '\n' << int(order.mission) << ' ' << order.target << ' ' << order.sector << ' ' << order.issued_round << ' '
        << order.reviewed_round << ' ' << order.approach << ' ' << order.stalled << ' ' << order.reserve_city << ' '
        << order.reserve_unit << ' ' << order.expedition_transport << ' ' << order.expedition_ship << '\n' << ignored.size();
    for (int tile : ignored) out << ' ' << tile;
    out << '\n';
}

inline int restore_duel_sidecar(const std::filesystem::path& dir, const runtime::GameState& game,
                               rules::PlatformRandom& advisor, rules::FrontOrder& order, std::set<int>& ignored,
                               const std::string& experiment) {
    std::ifstream in(dir/"duel.tsv");
    std::string version;
    int step, round, seat, mission;
    if (!(in >> version >> step >> round >> seat) || version != "duel-v2" || step < 0 ||
        round != game.battle.round || seat != game.turn.current_country) throw std::runtime_error("Wrong duel checkpoint");
    const auto bytes = read_file(dir/"game.ew4save");
    for (auto b : std::span(bytes).last(4)) {
        unsigned crc;
        if (!(in >> crc) || crc != std::to_integer<unsigned>(b)) throw std::runtime_error("Duel checkpoint CRC differs");
    }
    std::string recorded;
    if (!(in >> std::quoted(recorded)) || recorded != experiment) throw std::runtime_error("Duel experiment differs");
    rules::PlatformRandom::State state;
    in >> state.rear;
    for (auto& word : state.words) in >> word;
    std::size_t count = 0;
    if (!(in >> mission >> order.target >> order.sector >> order.issued_round >> order.reviewed_round >> order.approach
             >> order.stalled >> order.reserve_city >> order.reserve_unit >> order.expedition_transport >> order.expedition_ship
             >> count) || mission < 0 || mission > int(rules::FrontMission::restore_supply) || count > game.position.tiles.size())
        throw std::runtime_error("Invalid advisor checkpoint");
    order.mission = static_cast<rules::FrontMission>(mission);
    for (std::size_t n = 0; n < count; ++n) {
        int tile;
        if (!(in >> tile) || tile < 0 || tile >= game.position.grid.tile_count() || !ignored.insert(tile).second)
            throw std::runtime_error("Invalid advisor ignored set");
    }
    std::string trailing;
    if (in >> trailing) throw std::runtime_error("Trailing duel checkpoint data");
    advisor.restore(state);
    return step;
}

// The rng ledger belongs to the equality oracle on both runs, independently of tactical probes.
class Stage0bCheckpoints {
public:
    Stage0bCheckpoints(const Stage0bOptions& options, const std::filesystem::path& dir) : options_(options), dir_(dir) {
        rng_.exceptions(std::ios::badbit | std::ios::failbit);
        rng_.open(dir/"rng.tsv");
        rng_ << "step\tround\tseat\tbattle\tplatform_rear_words\tstrategy\tadvisor_rear_words\n";
    }
    void observe(int step, const runtime::GameState& game, const rules::CombatDefinitions& defs,
                 const rules::PlatformRandom& advisor, const rules::FrontOrder& order, const std::set<int>& ignored) {
        rng_ << step << '\t' << game.battle.round << '\t' << game.turn.current_country << '\t' << random_states(game,advisor) << '\n';
        const auto save = [&](const char* name) {
            if (written_.insert(name).second) write_stage_checkpoint(dir_/name,game,defs,step,advisor,order,ignored,options_.experiment);
        };
        if (options_.cutoff && step == options_.cutoff) save("cutoff");
        if (options_.checkpoints && step > 0) {
            const bool ai = rules::computer_turn(game.position,game.turn.current_country);
            if (ai && !game.ai.submitted && !game.ai.followup && game.turn.prompt == rules::TurnPrompt::none) save("planning");
            if (game.ai.submitted) save("submitted");
            if (game.ai.followup && game.ai.followup->kind == rules::AiCommandKind::attack) {
                if (game.ai.submitted && game.ai.submitted->kind == rules::AiCommandKind::move) save("move_attack");
                if (!game.ai.submitted) save("followup");
            }
            if (!ai && !ignored.empty()) save("advisor");
            if (previous_seat_ >= 0 && game.turn.current_country != previous_seat_ && ignored.empty()) save("turn");
        }
        previous_seat_ = game.turn.current_country;
    }
private:
    Stage0bOptions options_;
    std::filesystem::path dir_;
    std::ofstream rng_;
    int previous_seat_ = -1;
    std::set<std::string> written_;
};
} // namespace ew4::tools
