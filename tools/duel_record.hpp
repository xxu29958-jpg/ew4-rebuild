#pragma once

#include "persistence/game_save.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <numeric>

namespace ew4::tools {
// Measurements observe committed game state; their clocks and files never feed the AI.
class DuelRecord {
public:
    using Clock = std::chrono::steady_clock;
    DuelRecord(const std::filesystem::path& directory, const std::string& scenario, int seat,
               unsigned seed, const std::string& home, const std::string& away, bool domination,
               bool steady, int limit, const std::string& content) : directory_(directory), seat_(seat) {
        if (!std::filesystem::create_directory(directory))
            throw std::runtime_error("Experiment output must be a new directory");
        open(rows_, "rounds.tsv");
        open(commands_, "commands.tsv");
        open(cities_,"cities.tsv");
        cities_ << "round\ttile\tprevious_seat\tnew_seat\theld_since\tstep\n";
        open(timing_, "timing.tsv");
        std::ofstream meta;
        open(meta, "experiment.tsv");
        meta << "scenario\tseat\tseed\tplayer_policy\tenemy_policy\tdomination\tsteady\tobservation_rounds\tcontent\n"
             << scenario << '\t' << seat << '\t' << seed << '\t' << home << '\t' << away << '\t'
             << domination << '\t' << steady << '\t' << limit << '\t' << content << '\n';
        rows_ << "round\tseat\tcountry\tgold\tindustry\tfood\ttiles\tcities\tports\tunits\tships"
                 "\tstrength\tkills\tflags\tcity_gains\tcity_losses\tmission\tsector\ttarget\tissued\tdepot_stock\tmanufacturing\tin_transit\tequipped\n";
        commands_ << "step\tround\tseat\tkind\tsource\ttarget\tcard\toffer\n";
        timing_ << "round\tplanning_ticks\tplanning_p95_us\tsettlements\tsettle_p95_us\telapsed_ms\n";
    }
    void command(int step, int round, int seat, const std::string& kind, int source, int target, int card, int offer) {
        commands_ << step << '\t' << round << '\t' << seat << '\t' << kind << '\t' << source << '\t'
                  << target << '\t' << card << '\t' << offer << '\n';
    }
    void timed(bool planning, Clock::time_point start) {
        (planning ? planning_ : settlements_).push_back(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
    }
    void observe_cities(const runtime::GameState& game, int step) {
        for (int tile : city_tiles_) {
            const auto& site = game.position.tiles[tile];
            const int owner = site.construction && site.construction->type == 0 ? site.country.value_or(-1) : -1;
            if (owner == city_owner_[tile]) continue;
            cities_ << game.battle.round << '\t' << tile << '\t' << city_owner_[tile] << '\t'
                    << owner << '\t' << held_since_[tile] << '\t' << step << '\n';
            ++gains_[owner];
            ++losses_[city_owner_[tile]];
            held_since_[tile] = game.battle.round;
            city_owner_[tile] = owner;
        }
    }
    void snapshot(const runtime::GameState& game, const rules::CombatDefinitions& defs,
                  const rules::FrontOrder* advisor_order = nullptr) {
        const auto& p = game.position;
        if (city_owner_.empty()) {
            city_owner_.assign(p.tiles.size(),-1);
            held_since_.assign(p.tiles.size(),game.battle.round);
            for (int tile = 0; tile < p.grid.tile_count(); ++tile) {
                const auto& t = p.tiles[tile];
                if (!t.construction || t.construction->type != 0) continue;
                city_tiles_.push_back(tile);
                city_owner_[tile] = t.country.value_or(-1);
            }
        } else observe_cities(game,0);
        for (const auto& [id, country] : p.countries) {
            int cities=0, ports=0, units=0, ships=0, strength=0, flags=0, stock=0, work=0, equipped=0;
            for (int i : country.territory_order) {
                const auto& t = p.tiles.at(i);
                const auto markers = rules::battle_objective_markers(t);
                flags += markers.area + markers.unit;
                cities += t.construction && t.construction->type == 0;
                ports += t.construction && t.construction->type == 3;
                if (auto depot=p.depots.find(i); depot!=p.depots.end()) {
                    stock+=std::accumulate(depot->second.stock.begin(),depot->second.stock.end(),0);
                    work+=depot->second.production!=rules::OrdnanceId::none;
                }
                if (!t.unit) continue;
                equipped+=t.unit->equipment!=rules::OrdnanceId::none;
                ++units;
                strength += t.unit->strength;
                ships += defs.armies.at(t.unit->definition_index).category == rules::ArmyCategory::navy;
            }
            const auto& funds = country.resources;
            const auto& order = id == seat_ && advisor_order ? *advisor_order : country.front;
            rows_ << game.battle.round << '\t' << id << '\t' << country.name << '\t' << funds.money << '\t'
                  << funds.industry << '\t' << funds.food << '\t' << country.territory_order.size() << '\t'
                  << cities << '\t' << ports << '\t' << units << '\t' << ships << '\t' << strength << '\t'
                  << std::accumulate(country.kills_by_type.begin(),country.kills_by_type.end(),0) << '\t'
                  << flags << '\t' << gains_[id] << '\t' << losses_[id] << '\t' << static_cast<int>(order.mission) << '\t' << order.sector << '\t'
                  << order.target << '\t' << order.issued_round << '\t' << stock << '\t' << work << '\t'
                  << std::count_if(p.consignments.begin(),p.consignments.end(),[&](const auto& c){return c.country==id;})
                  << '\t' << equipped << '\n';
        }
        gains_.clear();
        losses_.clear();
        cities_.flush();
        rows_.flush();
    }
    void finish_round(int round) {
        timing_ << round << '\t' << planning_.size() << '\t' << percentile(planning_) << '\t'
                << settlements_.size() << '\t' << percentile(settlements_) << '\t'
                << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-round_start_).count() << '\n';
        planning_.clear();
        settlements_.clear();
        round_start_ = Clock::now();
    }
    void checkpoint(const runtime::GameState& game, const rules::CombatDefinitions& defs, const char* filename) {
        const auto data = persistence::encode_game_save(game,1,defs);
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(directory_/filename,std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
    }
    void complete(int steps) {
        std::ofstream file;
        open(file,"steps.txt");
        file << steps << '\n';
    }
    void failure(const std::string& reason) {
        std::ofstream file;
        open(file,"failure.txt");
        file << reason << '\n';
    }
private:
    void open(std::ofstream& stream, const char* filename) {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(directory_/filename);
    }
    static long long percentile(std::vector<long long>& samples) {
        if (samples.empty()) return 0;
        auto it = samples.begin() + (samples.size()*95+99)/100-1;
        std::nth_element(samples.begin(),it,samples.end());
        return *it;
    }
    std::filesystem::path directory_;
    std::ofstream rows_, commands_, timing_, cities_;
    int seat_;
    std::vector<int> city_tiles_, city_owner_, held_since_;
    std::map<int,int> gains_, losses_;
    std::vector<long long> planning_, settlements_;
    Clock::time_point round_start_ = Clock::now();
};
} // namespace ew4::tools
