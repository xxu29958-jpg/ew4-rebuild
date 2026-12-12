#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "stage0b_trace.hpp"
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;
namespace fs = std::filesystem;

void check(bool value, const char* error) { if (!value) throw std::runtime_error(error); }

std::map<std::string,std::string> single_row(const fs::path& file) {
    std::ifstream in(file);
    std::string header,row,extra;
    check(std::getline(in,header) && std::getline(in,row) && !std::getline(in,extra),"Expected exactly one action");
    std::istringstream names(header), values(row);
    std::map<std::string,std::string> out;
    std::string name,value;
    while (std::getline(names,name,'\t')) {
        check(bool(std::getline(values,value,'\t')),"Missing trace column");
        out.emplace(name,value);
    }
    return out;
}
void settle(runtime::GameState& g, const CombatDefinitions& defs, bool instant, tools::Stage0bTrace* trace) {
    if (trace) trace->step(41,g.battle.round,0,g.ai);
    auto tick = advance_ai_tick(g.position,defs,g.battle,g.turn,g.headquarters,g.ai,g.bounds,
                                g.battle_random,g.platform_random,instant,AiPolicy::enhanced,&g.strategy_random);
    if (trace) trace->ai_tick(tick,g.ai);
    if (instant) {
        check(tick.status == AiTickStatus::executed && tick.action.has_value(),"Expected instant attack");
    } else {
        check(tick.status == AiTickStatus::submitted && g.ai.submitted.has_value(),"Expected queued attack");
        if (trace) trace->step(42,g.battle.round,0,g.ai);
        (void)settle_ai_command(g.position,defs,g.battle,g.turn,g.headquarters,g.ai,g.battle_random,g.platform_random);
    }
}

void verify(const fs::path& assets, const fs::path& recorded, const fs::path& work) {
    std::ifstream catalog_file(assets/"combat-catalog.txt"), content_file(assets/"content-id.txt");
    const auto catalog = content::read_combat_catalog(catalog_file);
    std::ostringstream content;
    content << content_file.rdbuf();
    auto saved = persistence::decode_game_save(tools::read_file(recorded/"initial.ew4save"),content.str(),catalog.definitions);
    check(saved.format_version == 28 || saved.format_version == persistence::current_game_format,
          "Expected a v28 or current paired game");
    auto& g = saved.state;
    g.turn.current_country = 0;
    g.turn.prompt = TurnPrompt::none;
    g.position.countries.at(0).ai_controlled = true;
    auto& target = g.position.tiles.at(6797);
    target.construction.reset();
    target.installation = 0;
    target.installation_durability = 1;
    target.unit.value().strength = 1;
    g.ai.followup = AiFollowup{AiCommandKind::attack,-1,6798,6797,g.position.tiles.at(6798).unit.value().identity};
    const auto dir = work/("settlement-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(dir);
    for (bool instant : {true,false}) {
        auto control = g, observed = g;
        settle(control,catalog.definitions,instant,nullptr);
        const auto trace_dir = dir/(instant ? "instant" : "queued");
        {
            tools::Stage0bTrace trace(trace_dir);
            settle(observed,catalog.definitions,instant,&trace);
        }
        check(control.position == observed.position && control.ai == observed.ai &&
              control.battle_random.state() == observed.battle_random.state() &&
              control.platform_random.state() == observed.platform_random.state() &&
              control.strategy_random.state() == observed.strategy_random.state(),"Probe changed settlement");
        const auto before = single_row(trace_dir/"actions.tsv"), after = single_row(trace_dir/"settlements.tsv");
        check(before.at("step") == (instant ? "41" : "42") && before.at("command_id") == after.at("command_id") &&
              before.at("actor_unit_id") == "5" && before.at("target_unit_id") == "23" &&
              before.at("defender_hp_before") == "1" && before.at("inst_durability_before") == "1","Lost pre-state");
        check(after.at("applied") == "1" && after.at("defender_cleared") == "1" && after.at("hp_delta") == "-1" &&
              after.at("inst_present_after") == "0" && after.at("inst_durability_delta") == "-1" &&
              observed.position.tiles.at(6797).installation_durability == 100,"Mistook reset slot for a surviving fort");
    }
    std::cout << dir.string() << '\n';
}
}
int main(int argc, char** argv) {
    try {
        check(argc==4,"Expected assets, paired initial save directory and scratch");
        verify(argv[1],argv[2],argv[3]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
