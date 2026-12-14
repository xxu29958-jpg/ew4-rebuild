// Same-archive conditional first national reviews. One seat per independent copy.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;
namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string read_text(const fs::path& file) {
    const auto bytes=tools::read_file(file);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
std::string rng(const runtime::GameState& w) {
    // Exact states for paired comparisons. No extra draw.
    std::ostringstream out;
    out<<w.battle_random.state()<<'\t'<<w.strategy_random.state()<<'\t'<<w.platform_random.state().rear;
    for (auto word : w.platform_random.state().words) out<<','<<word;
    return out.str();
}
bool accepted(const AiCommandResult& result) {
    return std::visit([](const auto& x){
        using T=std::decay_t<decltype(x)>;
        if constexpr(std::is_same_v<T, MovementResult>) return x.status==MovementStatus::applied;
        else if constexpr(std::is_same_v<T, AttackResult>) return x.status==AttackStatus::applied;
        else if constexpr(std::is_same_v<T, SupplyResult>) return x.accepted;
        else return x.purchased;
    },result.action);
}
struct Tables {
    std::ofstream seats,units,roots;
    explicit Tables(const fs::path& p)
        :seats(p/"seats.tsv"),units(p/"units.tsv"),roots(p/"roots.tsv"){
        seats<<"game\tseat\tstarted\tfood_before\tfood\tpressure\ttroops\tbroken\tpool\tbefore\tafter"
               "\tnodes\troots\tchosen\tscore\tprimary\tstatus\tkind\tsrc\tmid\tdst\tcmd\tfrom\tto\tcard"
               "\tok\tpre_draw_free\tbattle\tstrategy\tplatform\n";
        units<<"game\tseat\tuid\tsrc\tcommand\tcategory\tstrength\told_morale\tmorale\tisolated\tmove\tbehavior"
               "\tpool\told_sector\told_target\told_eta\teligible\tnew_sector\tnew_target\tnew_eta\tdeparted"
               "\tcurrent\ttactical\tstatus\tfeasible_mentions\tscored_mentions\tselected\n";
        roots<<"game\tseat\tid\tchosen\tfeasible\tscore\tnodes\tbindings\tbroken\tbroken_away\tlabel\n";
    }
};
struct Assignment {
    int sector=-1,target=-1,departed=-1,reviewed=-1;
    const TheaterDirective* directive=nullptr;
};
using Assignments=std::map<std::uint64_t,Assignment>;
Assignments assignments(const CombatCountrySnapshot& country) {
    Assignments a;
    for(const auto& [sector,d]:country.theater_directives) for(auto id:d.assigned_reserves) {
        const int from=d.reserve_departures.contains(id)?d.reserve_departures.at(id):-1;
        require(a.emplace(id,Assignment{sector,d.target,from,d.reviewed_round,&d}).second,"duplicate binding");
    }
    return a;
}
void analyze(Tables& out,const CombatDefinitions& defs,const persistence::SavedGame& save,
             const std::string& game,int seat) {
    auto w=save.state;
    auto& b=w.position;
    const auto& orig=save.state.position;
    const auto& initial=orig.countries.at(seat);
    require(!w.ai.submitted && !w.ai.followup && initial.ai_controlled && !b.delegated_turn,"unsafe context");
    w.battle.round_limit=1000;
    w.battle.player_won.reset();
    w.turn=BattleTurnCursor{seat};
    require(!refresh_battle_result(b,w.battle) && candidate_theater_policy(b,w.battle,AiPolicy::enhanced),
            "invalid context");
    if (!initial.turn_started) begin_country_turn(b,defs,seat,w.battle.round);
    const auto& nation=b.countries.at(seat);
    const auto ours=formation_tiles(b,seat);
    std::map<std::uint64_t,int> at;
    int broken=0;
    for(auto tile:ours) {
        const auto& unit=*b.tiles.at(tile).unit;
        require(at.emplace(unit.identity,tile).second,"duplicate identity");
        broken+=unit.morale==-3;
    }
    const auto prior=assignments(nation);
    auto next=w;
    JointDecisionTrace trace;
    const auto first=advance_ai_tick(next.position,defs,next.battle,next.turn,next.headquarters,next.ai,next.bounds,
                                     next.battle_random,next.platform_random,false,AiPolicy::enhanced,
                                     &next.strategy_random,&trace);
    require(trace.country==seat && trace.round==1000 && trace.nodes_evaluated<=96,"unexpected review");
    const auto& revised=next.position.countries.at(seat);
    const auto after=assignments(revised);
    const auto plan=first.plan.value_or(AiPlan{});
    const auto command=next.ai.submitted;
    const bool no_draw=rng(next)==rng(w);

    // Inspect selection on the unchanged pre-review state with the same product scope.
    {
        CandidateDecision context(seat,candidate_theater_policy(b,w.battle,AiPolicy::enhanced));
        const auto visible=compute_theater_visibility(b,defs,seat);
        ReachabilityCache routes(b,defs,visible,JointSearchConfig{}.reserve_reach_turns);
        const auto by_id=index_reserves(collect_reserve_pool(b,defs,seat,visible,nation.theater_directives));
        std::map<std::uint64_t,int> mentions,scored,selected;
        for (const auto& root:trace.candidates) {
            int n=0,stuck=0,away=0;
            for(const auto& d:root.directives) for(const auto id:d.assigned_reserves) {
                ++n;
                if (root.feasible) ++mentions[id];
                if (root.feasible && root.nodes_evaluated>0) ++scored[id];
                if (trace.chosen_candidate_id==root.id) ++selected[id];
                if (at.contains(id) && b.tiles.at(at.at(id)).unit->morale==-3) {
                    ++stuck;
                    if (d.target!=at.at(id)) ++away;
                }
            }
            out.roots<<game<<'\t'<<seat<<'\t'<<root.id<<'\t'<<(trace.chosen_candidate_id==root.id)
                     <<'\t'<<root.feasible<<'\t'<<root.total_score<<'\t'<<root.nodes_evaluated<<'\t'<<n
                     <<'\t'<<stuck<<'\t'<<away<<'\t'<<(root.label.empty()?"-":root.label)<<'\n';
        }
        for (const auto& [id,src]:at) {
            const auto& unit=b.tiles.at(src).unit.value();
            const auto& old=orig.tiles.at(src).unit;
            const auto pre=prior.contains(id)?prior.at(id):Assignment{};
            const auto post=after.contains(id)?after.at(id):Assignment{};
            if (!pre.directive && !post.directive && unit.morale!=-3 && !mentions.contains(id)) continue;
            const bool tactical=has_tactical_reserve_assignment(next.position,defs,seat,src);
            const bool eligible=pre.directive && renewable_reserve(b,defs,by_id,routes,id,pre.target);
            const auto eta=[&](int target){return target<0?-1:routes.reserve_arrival_turns(src,target);};
            const char* status=post.directive?theater_reserve_status(*post.directive,id,src):"-";
            out.units<<game<<'\t'<<seat<<'\t'<<id<<'\t'<<src<<'\t'<<unit.command_sector
                     <<'\t'<<int(defs.armies.at(unit.definition_index).category)<<'\t'<<unit.strength
                     <<'\t'<<(old && old->identity==id?int(old->morale):99)<<'\t'<<int(unit.morale)
                     <<'\t'<<unit.turns_isolated<<'\t'<<unit.movement<<'\t'<<int(unit.behavior)
                     <<'\t'<<by_id.contains(id)<<'\t'<<pre.sector<<'\t'<<pre.target<<'\t'<<eta(pre.target)
                     <<'\t'<<eligible<<'\t'<<post.sector<<'\t'<<post.target<<'\t'<<eta(post.target)
                     <<'\t'<<post.departed<<'\t'<<(post.reviewed==1000)<<'\t'<<tactical<<'\t'<<(status?status:"-")
                     <<'\t'<<mentions[id]<<'\t'<<scored[id]<<'\t'<<selected[id]<<'\n';
        }
        out.seats<<game<<'\t'<<seat<<'\t'<<initial.turn_started<<'\t'<<initial.resources.food<<'\t'<<nation.resources.food
                 <<'\t'<<nation.morale_pressure<<'\t'<<ours.size()<<'\t'<<broken<<'\t'<<by_id.size()
                 <<'\t'<<prior.size()<<'\t'<<after.size()<<'\t'<<trace.nodes_evaluated<<'\t'<<trace.candidates.size()
                 <<'\t'<<trace.chosen_candidate_id<<'\t'<<(trace.chosen()?trace.chosen()->total_score:0)
                 <<'\t'<<revised.front.target<<'\t'<<int(first.status)<<'\t'<<(first.plan?int(plan.kind):-1)
                 <<'\t'<<plan.source<<'\t'<<plan.intermediate<<'\t'<<plan.destination<<'\t'<<(command?int(command->kind):-1)
                 <<'\t'<<(command?command->source:-1)<<'\t'<<(command?command->target:-1)<<'\t'<<(command?command->card:-1);
    }
    int ok=-1;
    if (command) {
        const auto applied=settle_ai_command(next.position,defs,next.battle,next.turn,next.headquarters,next.ai,
                                             next.battle_random,next.platform_random,AiPolicy::enhanced);
        ok=int(accepted(applied));
    }
    out.seats<<'\t'<<ok<<'\t'<<no_draw<<'\t'<<rng(next)<<'\n';
}
} // namespace
int main(int argc,char** argv) try {
    require(argc>=5,"assets new_directory save seat-list [save seat-list...]");
    require(argc%2==1,"argument count");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    require(fs::create_directory(argv[2]),"use a fresh destination");
    Tables out(argv[2]);
    for (int i=3;i<argc;i+=2) {
        const fs::path file=argv[i];
        const auto game=file.parent_path().filename().string();
        std::string spec=argv[i+1];
        std::replace(spec.begin(),spec.end(),',',' ');
        std::istringstream seats(spec);
        const auto bytes=tools::read_file(file);
        const auto original=persistence::decode_game_save(bytes,content,defs);
        const auto& b=original.state.battle;
        require(original.format_version==29 && b.round==1000 && b.round_limit==999 && b.player_won==false,"archive type");
        int seat;
        while (seats>>seat) {
            std::cerr<<game<<' '<<seat<<'\n';
            analyze(out,defs,original,game,seat);
        }
        require(seats.eof() && persistence::encode_game_save(original.state,original.generation,defs,original.viewport)==bytes,
                "archive drift or malformed seat list");
    }
    require(out.seats.flush() && out.units.flush() && out.roots.flush(),"write failure");
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
