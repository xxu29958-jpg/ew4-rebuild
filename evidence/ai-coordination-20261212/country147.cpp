// Offline only. Match a saved root to its previous independent plan and outcome,
// then follow actual game commands until control changes. Never act for a player.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_commitment.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"
#include <fstream>
#include <set>

namespace {
using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;
std::string label;
int tick;
template<class... T> void row(const char* kind, const T&... fields) {
    std::cout << kind << '\t' << label << '\t' << tick;
    ((std::cout << '\t' << fields), ...);
    std::cout << '\n';
}
void ensure(bool ok, const char* why) {
    if (!ok) throw std::logic_error(label + "@" + std::to_string(tick) + ": " + why);
}
int where(const CombatSnapshot& b, int seat, std::uint64_t id) {
    if (id) for (int t : formation_tiles(b,seat)) {
        if (b.tiles.at(t).unit && b.tiles.at(t).unit->identity==id) return t;
    }
    return -1;
}
int span_distance(const CombatSnapshot& b,int tile,int goal){
    return tile>=0 && goal>=0 ? b.grid.distance(tile,goal) : -1;
}
int owner(const CombatSnapshot& b,int t) {
    return t < 0 ? -1 : b.tiles.at(t).country.value_or(-1);
}
void finances(const CombatSnapshot& b,int seat) {
    const auto& n=b.countries.at(seat);
    std::int64_t gold=0, ind=0;
    for(const auto& [sec,local]:n.sector_budgets) {
        gold+=local.money; ind+=local.industry;
        ensure(local.money>=0 && local.industry>=0,"local overdraft");
        row("L",sec,local.money,local.industry);
    }
    row("B",n.resources.money,n.resources.industry,n.resources.food,gold,ind,
        n.support_sector,n.support_grant.money,n.support_grant.industry);
}
void snapshot(const CombatSnapshot&,const CombatDefinitions&,int,bool);
struct CommandView final : DecisionObserver {
    const CombatDefinitions* defs=nullptr;
    std::string via="-",planner="-",outcome="-";
    int anchor=-1,goal=-1,mission=-1,sector=-1,role=-1,actor_sector=-1,guard=-1;
    int oep_anchor=-1,oep_target=-1,oep_sector=-1,alternatives=0;
    std::uint64_t unit=0;
    int count=0,reviews=0;
    void front_candidate(const CombatSnapshot&,int,const FrontOrder&,const TheaterBeliefState*,
                         std::span<const std::uint8_t>,FrontMission,int,int,int,int,int,bool) override {}
    void national_review(const JointDecisionTrace& t,const CombatSnapshot& b) override {
        ensure(++reviews==1 && t.nodes_evaluated<=96 && t.chosen(),"unexpected national choice");
        const auto& n=b.countries.at(t.country);
        const auto& w=*t.chosen();
        row("N",t.country,t.round,t.info_set_hash,t.nodes_evaluated,t.chosen_candidate_id,
            w.label,n.front.sector,int(n.front.mission),n.front.target,n.front.reserve_unit,n.front.reserve_city);
        ensure(n.theater_directives.size()==w.directives.size(),"lost sector");
        snapshot(b,*defs,t.country,true);
        std::set<std::uint64_t> assignments;
        std::int64_t m=0,i=0,f=0;
        for(const auto& x:w.directives){
            const auto& d=n.theater_directives.at(x.sector);
            auto copy=d;copy.reserve_departures=x.reserve_departures;
            ensure(copy==x,"committed order changed");
            for(auto id:d.assigned_reserves)ensure(assignments.insert(id).second,"duplicated reserve");
            m+=d.budget_floor.money;i+=d.budget_floor.industry;f+=d.budget_floor.food;
        }
        ensure(m<=n.resources.money && i<=n.resources.industry && f<=std::max(0,n.resources.food),"overcommitment");
    }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_decision(const OepDecisionTelemetry& q) override {
        oep_anchor=q.anchor_tile;oep_sector=q.sector;oep_target=q.directive_target;outcome=q.outcome;
    }
    void oep_candidate(int,int,bool wait,bool) override {alternatives+=!wait;}
    void opportunity(const CombatSnapshot& b,const CombatDefinitions& d,int seat,const PlanObservation& w,
                     const std::optional<AiPlan>& p) override {
        ++count; via=w.source;planner=w.planner_owner;anchor=w.anchor;
        if(w.order){goal=w.order->target;mission=int(w.order->mission);sector=w.order->sector;}
        if(!p || p->source<0 || !b.tiles.at(p->source).unit) return;
        const auto& cell=b.tiles.at(p->source);
        if(cell.force_country()!=seat)return;
        unit=cell.unit->identity;actor_sector=cell.unit->command_sector;
        for(const auto& [s,x]:b.countries.at(seat).theater_directives)
            if(std::ranges::find(x.assigned_reserves,unit)!=x.assigned_reserves.end()) role=s;
        if(role!=-1 || planner=="besieged_relief"){
            if(w.visible.empty())guard=reserve_ai_garrison(b,d,p->source,true,compute_theater_visibility(b,d,seat));
            else guard=reserve_ai_garrison(b,d,p->source,true,w.visible);
        }
    }
    void before_action(const CombatSnapshot&,int,std::string_view,int,int)override{}
    void after_action(const CombatSnapshot&,bool,const AttackResult*)override{}
};

void snapshot(const CombatSnapshot& b,const CombatDefinitions& d,int seat,bool before) {
    const auto& n=b.countries.at(seat);
    const CandidateDecision scope(seat,true);
    auto visible=compute_theater_visibility(b,d,seat);
    ReachabilityCache reach(b,d,visible,JointSearchConfig{}.reserve_reach_turns);
    finances(b,seat);
    for(const auto& [s,x]:n.theater_directives){
        int t=x.target;
        const bool own=owner(b,t)==seat,seen=t>=0 && is_tile_directly_visible(b,visible,t);
        const bool allied=owner(b,t)>=0 && !own && countries_allied(b,seat,owner(b,t));
        const Actor target=seen ? at(b,d,t):Actor{};
        const int type=t>=0 && b.tiles.at(t).construction ? int(b.tiles.at(t).construction->type):-1;
        const bool city=type>=0 && type!=4 && type!=255;
        const int danger=own && city ? threatened_objective(b,d,seat,t,true,visible):-1;
        const int entry=own && city && b.tiles.at(t).terrain_id!=1 ? int(city_entry_threatened(b,d,t,visible)):-1;
        int local=0,commanded=0;
        for(int u:formation_tiles(b,seat)){
            const auto& a=b.tiles.at(u).unit;
            if(a && a->command_sector==s){++local;commanded+=commands_unit(b,seat,u);}
        }
        row(before?"D":"Z",s,int(x.mission),t,x.committed_round,x.reviewed_round,x.priority,
            x.budget_floor.money,x.budget_floor.industry,x.budget_floor.food,x.lead_commander_id,
            x.assigned_reserves.size(),owner(b,t),allied,type,seen,target.owner,target.id,target.hp,
            danger,entry,local,commanded);
        for(auto id:x.assigned_reserves){
            const int u=where(b,seat,id);
            const Actor a=at(b,d,u);
            int movement=-1,morale=-5,behavior=-9,iso=-1,sector=-1,authority=-1,can=-1,guard=-1,eta=-1;
            int order_sector=-1,order_target=-1,order_mission=-1,first=-1;
            if(const auto pos=x.reserve_departures.find(id);pos!=x.reserve_departures.end())first=pos->second;
            if(u>=0){
                const auto& unit=*b.tiles.at(u).unit;
                sector=unit.command_sector;movement=unit.movement;morale=unit.morale;behavior=unit.behavior;
                iso=unit.turns_isolated;authority=commands_unit(b,seat,u);
                can=has_tactical_reserve_assignment(b,d,seat,u,&x);
                guard=reserve_ai_garrison(b,d,u,true,visible);
                if(t>=0 && before)eta=reach.reserve_arrival_turns(u,t);
                const TheaterDirective* used=nullptr;
                if(auto order=directive_front_order(b,d,seat,unit,&used)){
                    order_sector=order->sector;order_target=order->target;order_mission=int(order->mission);
                }
            }
            row(before?"R":"Y",s,id,u,sector,movement,morale,behavior,iso,a.category,a.hp,authority,can,
                guard,eta,span_distance(b,u,t),first,theater_reserve_status(x,id,u),order_sector,order_mission,order_target);
        }
    }
}
} // namespace

namespace ew4::rules::theater_search {
void observe_context147(const std::vector<SectorData>& sectors, const CombatSnapshot& board,int seat) {
    const auto& nation=board.countries.at(seat);
    for(const auto& sec:sectors){
        const auto& c=sec.coalition;
        const auto& s=sec.summary;
        const int u=where(board,seat,c.local_corps);
        const auto unit=u>=0?&*board.tiles.at(u).unit:nullptr;
        row("S",s.sector,s.player_owned,int(s.suggested_mission),s.target_tile,s.own_strength,
            s.own_units,s.enemy_threat,s.urgency,s.supply_health,sec.best_defend_city,sec.max_city_threat,
            sec.best_attack_target,sec.isolated_units,sec.interrupted_link_tile,sec.has_interrupted_link,
            sec.national_shortage,sec.allied_nearby_strength,sec.allied_sector_strength,c.target,
            int(c.mission),c.value,c.local_corps,u,unit?unit->behavior:-9,unit?unit->morale:-9,c.local_strength);
        if(auto it=nation.theater_directives.find(s.sector);it!=nation.theater_directives.end()){
            const auto& old=it->second;
            row("O",s.sector,int(old.mission),old.target,old.committed_round,old.reviewed_round,
                old.budget_floor.money,old.budget_floor.industry,old.assigned_reserves.size());
        }
    }
}
}

int main(int argc,char** argv) try {
    if(argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1)) return 2;
    const fs::path assets=argv[1], saves=argv[2];
    const auto cid=read_file_text(assets/"content-id.txt");
    std::istringstream catalog(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(catalog).definitions;
    std::string key,hash,path,ready,planned,settled;
    while(std::cin>>key>>hash>>ready>>planned>>settled>>std::ws && std::getline(std::cin,path)){
        label=key;tick=0;
        auto bytes=tools::read_file(fs::path(path));
        ensure(sha(bytes)==hash,"source drift");
        const auto original=persistence::decode_game_save(bytes,cid,d);
        auto g=original.state;
        auto& b=g.position;
        const auto encoded=[&]{return persistence::encode_game_save(g,original.generation,d,original.viewport);};
        while(g.turn.prompt!=TurnPrompt::none){
            ensure(++tick<64,"prompt loop");
            acknowledge_turn_prompt(b,d,g.battle,g.turn,g.battle_random);
        }
        tick=0;
        int seat=g.turn.current_country,round=g.battle.round;
        ensure(sha(encoded())==ready && !g.ai.submitted && !g.battle.player_won &&
               computer_turn(b,seat) && candidate_theater_policy(b,g.battle,AiPolicy::enhanced),"not a matched 1805 decision");
        row("I",original.format_version,seat,round,b.delegated_turn,b.player_sector,digest(random_state(g)),hash,
            b.countries.at(seat).name);
        bool first=false;
        int nreviews=0,queued=0,applied=0,rejected=0;
        std::string stop;
        for(;;) {
            if(g.battle.player_won){stop="terminal";break;}
            if(g.battle.round!=round || g.turn.prompt==TurnPrompt::round_notice){stop="round";break;}
            if(g.turn.current_country!=seat){stop="next";break;}
            if(!computer_turn(b,seat)){stop="player";break;}
            ensure(++tick<4096,"action loop");
            if(tick>1 && g.turn.prompt==TurnPrompt::none)(void)runtime::present_country_elimination(g);
            if(g.turn.prompt!=TurnPrompt::none){
                row("M",int(g.turn.prompt));
                acknowledge_turn_prompt(b,d,g.battle,g.turn,g.battle_random);
                continue;
            }
            const auto cash=b.countries.at(seat).resources;
            const auto pending=g.ai.submitted;
            const auto follow=g.ai.followup;
            const auto a=at(b,d,pending?pending->source:-1),z=at(b,d,pending?pending->target:-1);
            const auto rng=random_state(g);
            CommandView w;
            w.defs=&d;
            decision_observer=&w;
            const auto result=runtime::advance_computer_play(g,d,AiPolicy::enhanced);
            decision_observer=nullptr;
            nreviews+=w.reviews;
            ensure(nreviews==1,"wrong review count");
            const int status=int(result.status);
            const auto& next=b.countries.at(seat).resources;
            if(tick==1){
                ensure(sha(encoded())==planned,"plan hash mismatch");
                row("H",digest(random_state(g)),planned);
            }
            if(result.action){
                const auto& r=*result.action;
                ensure(pending && *pending==r.command && r.command.country==seat,"unmatched settlement");
                const auto& cmd=*pending;
                const bool ok=accepted(r);
                int mine=0,peer=0,side=0,area=0,cities=0;
                if(const auto* m=std::get_if<MovementResult>(&r.action);m && ok){
                    ensure(a.id && a.id==at(b,d,cmd.target).id && a.owner==seat,"displaced actor");
                    for(const auto& ch:m->territory_changes){
                        const auto& cell=b.tiles.at(ch.tile);
                        if((cell.terrain_id==1 && !cell.construction)||ch.before==seat||ch.after!=seat) continue;
                        ++area;
                        cities+=cell.construction && cell.construction->type!=4 && cell.construction->type!=255;
                    }
                }
                if(const auto* h=std::get_if<AttackResult>(&r.action);h && ok){
                    ensure(a.id && z.id && a.owner==seat && h->damage_steps.size()>=2,"missing actors");
                    mine=std::min(a.hp,h->damage_steps[0].damage);
                    peer=std::min(z.hp,h->damage_steps[1].damage);
                    side=h->side_damage;
                }
                const auto end=at(b,d,cmd.target);
                row("A",int(cmd.kind),cmd.source,cmd.target,cmd.card,ok,a.id,z.id,z.owner,z.host,
                    end.id,end.owner,end.host,mine,peer,side,area,cities,
                    cash.money-next.money,cash.industry-next.industry,cash.food-next.food,rng==random_state(g));
                applied+=ok;rejected+=!ok;
            }else{
                ensure(!pending,"lost submission");
                const auto& c=g.ai.submitted;
                const auto p=result.plan.value_or(AiPlan{});
                const int src=c?c->source:p.source,dst=c?c->target:p.intermediate;
                const auto actor=at(b,d,src);
                row("P",status,w.via,w.planner,w.anchor,w.sector,w.mission,w.goal,w.unit,w.actor_sector,w.role,
                    w.guard,w.oep_anchor,w.oep_sector,w.oep_target,w.outcome,w.alternatives,
                    int(p.kind),src,dst,c?int(c->kind):-1,c?c->card:-1,actor.id,actor.owner,
                    bool(follow),bool(g.ai.followup),rng==random_state(g),w.count);
                if(c){
                    ensure(c->country==seat,"other seat");
                    ++queued;
                }
            }
            if(!first && !g.ai.submitted){
                ensure(sha(encoded())==settled,"first settlement mismatch");
                first=true;
                row("J",digest(random_state(g)),settled);
            }
            if(result.status==AiTickStatus::country_advanced){stop="advanced";break;}
        }
        ensure(first && queued==applied+rejected && !g.ai.submitted,"incomplete first turn");
        ++tick;
        snapshot(b,d,seat,false);
        const auto state=encoded();
        ensure(persistence::decode_game_save(state,cid,d).state==g,"round trip");
        const std::string id=sha(state);
        const auto file=saves/(id+".ew4save");
        if(fs::exists(file))ensure(tools::read_file(file)==state,"state identity");
        else{
            std::ofstream out(file,std::ios::binary);
            out.write(reinterpret_cast<const char*>(state.data()),std::streamsize(state.size()));
            out.close();ensure(bool(out),"state write");
        }
        row("F",stop,g.turn.current_country,g.battle.round,g.battle.player_won.has_value(),
            applied,rejected,digest(random_state(g)),id,settled);
        std::cout.flush();ensure(bool(std::cout),"write");
    }
    return std::cin.eof()?0:1;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
