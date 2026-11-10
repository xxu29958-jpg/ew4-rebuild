#include "rules/ai_tactics.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
void require(bool value,const std::string& message) { if (!value) throw std::runtime_error(message); }
int read(std::istream& input) { int value; if (!(input >> value)) throw std::runtime_error("Truncated AI input"); return value; }
void expect(std::istream& input,const std::string& token) { std::string value; input >> value; require(value==token,"Expected "+token+", got "+value); }
void equal(int actual,int expected,const std::string& label) {
    require(actual==expected,label+": actual "+std::to_string(actual)+", expected "+std::to_string(expected));
}
void compare_original(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-AI-TACTICS");equal(read(input),1,"Version");
    expect(input,"CASES");equal(read(input),160,"Case count");
    int candidates_checked=0,plans_checked=0;
    for (int sample=0;sample<160;++sample) {
        try {
            expect(input,"CASE");equal(read(input),sample,"Case");
            const int source=read(input),left=read(input),top=read(input),right=read(input),bottom=read(input);
            const AiSearchBounds bounds{left,top,right,bottom};
            CombatSnapshot position{{7,7},std::vector<CombatTileSnapshot>(49),{}};
            CombatDefinitions definitions;
            definitions.terrain_type_by_id={{0,0},{1,1}};
            definitions.terrain_movement={{0,3},{1,2}};
            definitions.commanders.emplace(42,CommanderDefinition{{-1,-1,-1,-1}});
            for (int country=0;country<4;++country) {
                expect(input,"COUNTRY");const int group=read(input);const bool ai=read(input)!=0;
                position.countries.emplace(country,CombatCountrySnapshot{group,ai,0});
            }
            for (int id=0;id<49;++id) {
                expect(input,"TILE");equal(read(input),id,"Tile id");
                auto& tile=position.tiles[id];tile.active=read(input)!=0;tile.terrain_id=read(input);
                const int owner=read(input);if(owner>=0)tile.country=owner;
                tile.objective=read(input);tile.fire=read(input);tile.movement_cost=2;
                const int building=read(input),level=read(input),installation=read(input);const bool occupied=read(input)!=0;
                if(building>=0)tile.construction=ConstructionSnapshot{building,level};
                if(installation>=0)tile.installation=installation;
                const int type=read(input),category=read(input),grade=read(input),health=read(input),maximum=read(input);
                const int movement=read(input),morale=read(input),veteran=read(input),blocked=read(input),cooldown=read(input);
                const int transport=read(input),commander=read(input),objective=read(input),range=read(input);
                definitions.armies.push_back({type,static_cast<ArmyCategory>(category),grade,2,16,0,1,range,100,6,0});
                if(occupied) {
                    tile.unit=CombatUnitSnapshot{static_cast<std::size_t>(id),health,maximum,morale,veteran,cooldown,{}};
                    auto& unit=*tile.unit;unit.movement=movement;unit.attack_blocked=blocked!=0;
                    unit.transported=transport!=0;unit.objective=objective;unit.behavior=3;
                    if(commander)unit.commander=CommanderSnapshot{42,{},0,{-1,-1}};
                }
            }
            expect(input,"ORDER");
            for(int id=read(input);id!=-1;id=read(input))position.countries.at(0).territory_order.push_back(id);
            expect(input,"VALUES");
            for(int id=0;id<49;++id) {
                equal(ai_tile_value(position.tiles[id]),read(input),"Tile value "+std::to_string(id));
                equal(ai_effective_strength(position.tiles[id],definitions),read(input),"Effective strength "+std::to_string(id));
            }
            expect(input,"THREAT");equal(ai_nearby_threat(position,definitions,source,bounds),read(input),"Threat");
            expect(input,"ATTACKS");
            for(int target=read(input);target!=-1;target=read(input)) {
                equal(ai_attack_value(position,definitions,source,target),read(input),"Attack value "+std::to_string(target));
            }
            for(int iteration=0;iteration<3;++iteration) {
                expect(input,"CANDIDATES");const int category=read(input),count=read(input);
                const auto actual=query_ai_candidates(position,definitions,0,source,bounds,static_cast<AiCategory>(category));
                equal(static_cast<int>(actual.size()),count,"Candidate count, category "+std::to_string(category));
                for(int index=0;index<count;++index) {
                    const int first=read(input),second=read(input),score=read(input);
                    const std::string label="Candidate "+std::to_string(category)+"/"+std::to_string(index);
                    equal(actual[index].first,first,label+" first");equal(actual[index].second,second,label+" second");equal(actual[index].score,score,label+" score");
                    ++candidates_checked;
                }
            }
            expect(input,"PLAN");const bool exists=read(input)!=0;
            const int card=read(input),from=read(input),intermediate=read(input),destination=read(input),kind=read(input);
            const auto request=first_ai_unit(position,0);require(request.has_value()==exists,"First eligible unit availability");
            if(request) {
                std::vector<AiCandidate> candidates;
                for(auto category:request->categories) {
                    const auto generated=query_ai_candidates(position,definitions,0,request->source,bounds,category);
                    candidates.insert(candidates.end(),generated.begin(),generated.end());
                }
                const auto plan=select_ai_candidate(position,request->source,candidates);
                equal(plan.card,card,"Plan card");equal(plan.source,from,"Plan source");equal(plan.intermediate,intermediate,"Plan intermediate");
                equal(plan.destination,destination,"Plan destination");equal(static_cast<int>(plan.kind),kind,"Plan kind");++plans_checked;
            }
        } catch(const std::exception& error) { throw std::runtime_error("AI case "+std::to_string(sample)+": "+error.what()); }
    }
    expect(input,"END");std::string extra;require(!(input>>extra),"Trailing AI observation");
    std::cout<<"160 original positions matched, "<<candidates_checked<<" ordered candidates and "<<plans_checked<<" stationary-country plans\n";
}

void embedded() {
    CombatDefinitions definitions;
    definitions.armies.push_back({0,ArmyCategory::infantry,0,8,12,0,1,1,100,6,0});
    definitions.terrain_type_by_id={{0,0}};definitions.terrain_movement={{0,1}};definitions.terrain_penalties={{0,{0,0,0}}};
    CombatSnapshot position{{3,1},std::vector<CombatTileSnapshot>(3),{}};
    position.countries.emplace(0,CombatCountrySnapshot{1,true,0});
    position.countries.emplace(1,CombatCountrySnapshot{2,false,0});
    position.countries.at(0).territory_order={0,1};position.countries.at(1).territory_order={2};
    for(int i=0;i<3;++i){auto& tile=position.tiles[i];tile.active=true;tile.country=i==2?1:0;tile.movement_cost=1;}
    position.tiles[0].unit=CombatUnitSnapshot{0,100,100,0,0,0,{}};
    position.tiles[0].unit->movement=2;position.tiles[0].unit->behavior=1;
    position.tiles[2].unit=CombatUnitSnapshot{0,100,100,0,0,0,{}};
    const auto request=first_ai_unit(position,0);
    require(request && request->source==0 && request->categories==std::vector<AiCategory>{AiCategory::tactical_move,AiCategory::strategic_move,AiCategory::attack},"Original category order");
    const auto candidates=query_ai_candidates(position,definitions,0,0,{0,0,3,1},AiCategory::tactical_move);
    const auto plan=select_ai_candidate(position,0,candidates);
    require(plan.kind==AiPlanKind::move_attack && plan.intermediate==1 && plan.destination==2,"Move/attack plan");
    BattleRulesContext battle{1,2,0,1,{}};BattleRandom random(123);PlatformRandom platform(9);HeadquartersState headquarters;
    const auto movement=execute_movement(position,definitions,0,plan.source,plan.intermediate,battle,random,true);
    require(movement.status==MovementStatus::applied && !position.tiles[0].unit && position.tiles[1].unit,"Planned move reaches authoritative action");
    const auto attack=execute_attack(position,definitions,{0,1,2,true},battle,headquarters,random,platform);
    require(attack.status==AttackStatus::applied && position.tiles[2].unit->strength<100 && position.tiles[1].unit->attack_blocked,"Planned attack reaches authoritative settlement");
    const std::array<AiCandidate,3> negatives{{{1,-1,-10},{2,-1,-2},{0,-1,-3}}};
    equal(select_ai_candidate(position,1,negatives).intermediate,1,"Original negative floor selects first");
    const std::array<AiCandidate,2> tied{{{1,-1,10},{2,-1,10}}};
    equal(select_ai_candidate(position,1,tied).intermediate,1,"Tie preserves order");
    position.tiles[1].unit->behavior=77;position.tiles[1].unit->movement=2;
    const auto unknown=first_ai_unit(position,0);
    require(unknown && unknown->source==1 && unknown->categories.empty(),"Unknown behavior eligible without candidates");
    bool rejected=false;
    try{query_ai_candidates(position,definitions,0,1,{0,0,3,1},AiCategory::strategic_move);}catch(const std::logic_error&){rejected=true;}
    require(rejected,"Unimplemented strategic planner must not return fake empty results");
    std::cout<<"AI order, negative floor, unknown behavior and actual move/attack settlement passed\n";
}
}
int main(int argc,char** argv) {
    try { if(argc==1)embedded();else if(argc==2)compare_original(argv[1]);else throw std::runtime_error("Expected zero or one AI matrix path"); }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
