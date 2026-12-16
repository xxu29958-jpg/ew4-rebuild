#include "content/combat_catalog.hpp"
#include "rules/ai_production.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
int read(std::istream& stream){int v;if(!(stream>>v))throw std::runtime_error("Truncated production fixture");return v;}
void require(bool v,const std::string& m){if(!v)throw std::runtime_error(m);}
void expect(std::istream& s,const char* token){std::string v;s>>v;require(v==token,std::string("Expected ")+token+", got "+v);}
void equal(int actual,int expected,const std::string& label){require(actual==expected,label+": actual "+std::to_string(actual)+", expected "+std::to_string(expected));}

void original_content(const char* catalog_path,const char* observation_path){
    std::ifstream content(catalog_path),input(observation_path);
    const auto catalog=ew4::content::read_combat_catalog(content);
    expect(input,"EW4-PRODUCTION-CONTENT");equal(read(input),1,"Content observation version");
    expect(input,"CARDS");equal(read(input),47,"Original card count");equal(static_cast<int>(catalog.definitions.cards.size()),47,"Imported card count");
    for(int i=0;i<47;++i){
        const int id=read(input);equal(id,i,"Card order");const auto& card=catalog.definitions.cards.at(id);
        for(const int actual:{static_cast<int>(card.kind),card.army_type,card.grade,card.money,card.industry,card.build_rounds})equal(actual,read(input),"Loaded card "+std::to_string(id));
    }
    expect(input,"RECRUITS");equal(read(input),20,"Original construction level count");int count=0;
    for(const auto& [type,levels]:catalog.definitions.construction_recruits)for(std::size_t i=0;i<levels.size();++i){
        equal(read(input),type,"Construction type");equal(read(input),static_cast<int>(i)+1,"Runtime construction level");equal(read(input),static_cast<int>(levels[i].size()),"Recruit list size");
        for(const auto& recruit:levels[i]){equal(recruit.army_type,read(input),"Recruit type");equal(recruit.grade,read(input),"Recruit grade");}++count;
    }
    equal(count,20,"Imported construction levels");expect(input,"END");std::string extra;require(!(input>>extra),"Trailing original content");
    std::cout<<"47 cards and 20 construction recruit levels match initialized original runtime\n";
}

void original(const char* catalog_path,const char* matrix_path){
    std::ifstream content(catalog_path),input(matrix_path);
    const auto catalog=ew4::content::read_combat_catalog(content);
    require(catalog.definitions.cards.size()==47,"Frozen card definition count");
    expect(input,"EW4-PRODUCTION");equal(read(input),1,"Version");expect(input,"CASES");const int count=read(input);
    require(count>0&&count<=10000,"Invalid production case count");int prices=0,plans=0;
    for(int sample=0;sample<count;++sample){try{
        expect(input,"CASE");equal(read(input),sample,"Case");
        const ResourceAmounts balance{read(input),read(input),read(input)};const int seed=read(input);
        auto definitions=catalog.definitions;
        CombatSnapshot position{{7,7},std::vector<CombatTileSnapshot>(49),{}};
        position.countries.emplace(0,CombatCountrySnapshot{1,true,0});position.countries.emplace(1,CombatCountrySnapshot{2,false,0});
        for(auto& [id,country]:position.countries)country.resources=balance;
        expect(input,"COOLDOWNS");for(auto& cooldown:position.countries.at(0).card_cooldowns)cooldown=read(input);
        for(int id=0;id<49;++id){
            expect(input,"TILE");equal(read(input),id,"Tile ID");auto& tile=position.tiles[id];tile.active=read(input)!=0;tile.terrain_id=read(input);tile.country=read(input);tile.movement_cost=2;
            const int building=read(input),level=read(input),installation=read(input),occupied=read(input);
            if(building>=0)tile.construction=ConstructionSnapshot{building,level};
            if(installation>=0)tile.installation=installation;
            const int type=read(input),category=read(input),grade=read(input),movement=read(input),morale=read(input),veteran=read(input);
            const int blocked=read(input),cooldown=read(input),transport=read(input),skill=read(input),consumption=read(input),behavior=read(input);
            const auto definition_index=definitions.armies.size();definitions.armies.push_back({type,static_cast<ArmyCategory>(category),grade,0,0,0,1,1,100,6,consumption});
            if(occupied){
                tile.unit=CombatUnitSnapshot{definition_index,100,100,morale,veteran,cooldown,{}};auto& unit=*tile.unit;
                unit.movement=movement;unit.attack_blocked=blocked!=0;unit.transported=transport!=0;unit.behavior=behavior;
                if(skill>=0){require(definitions.commanders.emplace(1000000+id,CommanderDefinition{{skill,-1,-1,-1}}).second,"Fixture commander ID collision");unit.commander=CommanderSnapshot{1000000+id,{},1,{-1,-1}};}
            }
        }
        for(int country=0;country<2;++country){expect(input,"ORDER");equal(read(input),country,"Country order");for(int id=read(input);id!=-1;id=read(input))position.countries.at(country).territory_order.push_back(id);}
        expect(input,"COSTS");equal(read(input),2350,"Cost coverage");
        for(int target=-1;target<49;++target)for(int id=0;id<47;++id){
            equal(read(input),target,"Cost target");equal(read(input),id,"Card ID");
            const auto* tile=target<0?nullptr:&position.tiles.at(target);const auto cost=card_cost(definitions,id,tile);
            const std::string label="Card "+std::to_string(id)+" target "+std::to_string(target);
            equal(cost.money,read(input),label+" money");equal(cost.industry,read(input),label+" industry");equal(cost.food,read(input),label+" food");
            equal(can_afford_card(position.countries.at(0),definitions,id,tile),read(input),label+" affordability");++prices;
        }
        expect(input,"CAPACITY");
        for(int type=0;type<22;++type)for(int grade=0;grade<3;++grade)equal(ai_purchase_capacity(position.countries.at(0),definitions,type,grade),read(input),"Army capacity "+std::to_string(type)+"/"+std::to_string(grade));
        for(int id:{41,42,43,46})equal(ai_purchase_capacity(position.countries.at(0),definitions,id,0),read(input),"Special capacity");
        const auto availability=ai_production_availability(position,definitions,0);expect(input,"AVAILABILITY");
        for(int i=0;i<6;++i)equal(availability.category_flags[i],read(input),"Category flag");
        for(int i=0;i<22;++i)equal(availability.recruitment[i],read(input),"Recruitment slot "+std::to_string(i));
        for(int i=0;i<3;++i)equal(availability.installations[i],read(input),"Installation slot");
        equal(availability.transport,read(input),"Transport availability");
        PlatformRandom before(seed);expect(input,"RANDOM");equal(before.next(),read(input),"Availability consumes no random");
        expect(input,"PLAN");const bool exists=read(input)!=0;
        const int card=read(input),source=read(input),intermediate=read(input),destination=read(input),kind=read(input);
        PlatformRandom random(seed);const auto plan=plan_ai_unit(position,definitions,0,{0,0,7,7},random);require(plan.has_value()==exists,"Plan presence");
        if(plan){equal(plan->card,card,"Plan card");equal(plan->source,source,"Plan source");equal(plan->intermediate,intermediate,"Plan intermediate");equal(plan->destination,destination,"Plan destination");equal(static_cast<int>(plan->kind),kind,"Plan kind");++plans;}
        expect(input,"RANDOM");equal(random.next(),read(input),"Integrated plan random");
    }catch(const std::exception& error){throw std::runtime_error("Production case "+std::to_string(sample)+": "+error.what());}}
    expect(input,"END");std::string extra;require(!(input>>extra),"Trailing production observations");
    std::cout<<count<<" original production positions, "<<prices<<" card costs/affordability and "<<plans<<" production-fed unit plans matched\n";
}

void embedded(){
    CombatDefinitions definitions;
    definitions.cards.emplace(46,CardDefinition{CardKind::special,-1,0,40,0,0});
    definitions.cards.emplace(45,CardDefinition{CardKind::special,-1,0,0,0,0});
    definitions.armies.push_back({0,ArmyCategory::infantry,0,1,2,0,1,1,100,6,3});
    definitions.commanders.emplace(7,CommanderDefinition{{26,-1,-1,-1}});
    CombatTileSnapshot tile;tile.unit=CombatUnitSnapshot{0,100,100,0,0,0,CommanderSnapshot{7,{},1,{-1,-1}}};
    CombatCountrySnapshot country{1,true,0};country.resources={20,0,0};
    require(card_cost(definitions,46,&tile)==ResourceAmounts{20,0,0},"Transport general discount");
    require(can_afford_card(country,definitions,46,&tile) && !can_afford_card(country,definitions,46),"Target -1 must not inherit general discount");
    country.card_cooldowns[46]=1;require(!can_afford_card(country,definitions,46,&tile),"Card cooldown blocks affordability");
    country.card_cooldowns[46]=0;country.resources={6000,100,0};equal(ai_purchase_capacity(country,definitions,46,0),127,"Capacity cap");
    require(card_cost(definitions,45,&tile)==ResourceAmounts{30,0,9},"Training price and food");
    require(!can_afford_card(country,definitions,45,&tile),"Training checks food");
    country.resources.food=9;require(can_afford_card(country,definitions,45,&tile),"Training food boundary");
    require(!army_card(definitions,17,1),"Absent Ironclad grade is not a card");
    bool missing=false;try{(void)army_card(definitions,17,0);}catch(const std::out_of_range&){missing=true;}
    require(missing,"Missing present-grade definition must not become zero capacity");
    std::cout<<"Card target discounts, cooldowns, food and capacity boundary passed\n";
}
}
int main(int argc,char** argv){try{if(argc==1)embedded();else if(argc==3)original(argv[1],argv[2]);else if(argc==4&&std::string(argv[1])=="--content")original_content(argv[2],argv[3]);else throw std::runtime_error("Expected catalog and production matrix, or --content catalog observation");}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
