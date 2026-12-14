#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "content/combat_catalog.hpp"

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

using namespace ew4::rules;
namespace {
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
template<class T> T read(std::istream& input) { T value;require(bool(input>>value),"Truncated card action observation");return value; }
void expect(std::istream& input, const char* token) { require(read<std::string>(input)==token,std::string("Expected ")+token); }

std::vector<int> state_words(const CombatSnapshot& position) {
    const auto& country=position.countries.at(0);
    std::vector<int> words{country.resources.money,country.resources.industry,country.resources.food,country.turn_flag78};
    for(int id=0;id<9;++id) {
        const auto& t=position.tiles.at(id);
        const auto b=t.construction;
        const std::vector<int> tile{id,t.active,t.terrain_id,t.country.value_or(-1),b?b->type:-1,b?b->level:0,b?b->used:0,t.installation.value_or(-1),bool(t.unit)};
        words.insert(words.end(),tile.begin(),tile.end());
        if(!t.unit)continue;
        const auto& u=*t.unit;
        const std::vector<int> unit{
            static_cast<int>(u.definition_index/3),static_cast<int>(u.definition_index%3),
            u.strength,u.maximum_strength,u.movement,u.veteran_level,u.damage_experience,
            u.base_morale,u.morale_duration,u.morale,u.morale_situation,u.fire,u.objective,
            u.fort_cooldown,u.behavior,u.pending_behavior,u.behavior_round,u.death_event,
            u.transported,u.attack_blocked,u.recovery_requested,u.attack_available_cached,u.facing_positive,
            u.commander?u.commander->training:-1,u.commander?u.commander->definition_id-1000000:-1};
        words.insert(words.end(),unit.begin(),unit.end());
    }
    return words;
}

CombatSnapshot read_position(std::istream& input, CombatDefinitions& definitions, const char* token) {
    expect(input,token);
    CombatSnapshot position{{3,3},std::vector<CombatTileSnapshot>(9),{{0,{1,false,0}},{1,{2,true,0}}}};
    auto& c=position.countries.at(0);
    c.resources={read<int>(input),read<int>(input),read<int>(input)};c.turn_flag78=read<int>(input)!=0;
    c.army_country_name="fixture";
    for(int i=0;i<9;++i) {
        expect(input,"T");require(read<int>(input)==i,"Tile order changed");auto& t=position.tiles[i];
        t.active=read<int>(input)!=0;t.terrain_id=read<int>(input);t.country=read<int>(input);
        const int building=read<int>(input),level=read<int>(input),used=read<int>(input),installation=read<int>(input),occupied=read<int>(input);
        if(building>=0)t.construction=ConstructionSnapshot{building,level,-1,used!=0};
        if(installation>=0)t.installation=installation;
        position.countries.at(*t.country).territory_order.push_back(i);
        if(!occupied)continue;
        const int type=read<int>(input),grade=read<int>(input);
        CombatUnitSnapshot u{};u.definition_index=type*3+grade;
        u.strength=read<int>(input);u.maximum_strength=read<int>(input);u.movement=read<int>(input);
        u.veteran_level=read<int>(input);u.damage_experience=read<int>(input);u.base_morale=read<int>(input);
        u.morale_duration=read<int>(input);u.morale=read<int>(input);u.morale_situation=read<int>(input);
        u.fire=read<int>(input);u.objective=read<int>(input);u.fort_cooldown=read<int>(input);u.behavior=read<int>(input);
        u.pending_behavior=read<int>(input);u.behavior_round=read<int>(input);u.death_event=read<int>(input);
        u.transported=read<int>(input)!=0;u.attack_blocked=read<int>(input)!=0;u.recovery_requested=read<int>(input)!=0;
        u.attack_available_cached=read<int>(input)!=0;u.facing_positive=read<int>(input)!=0;
        const int training=read<int>(input),skill=read<int>(input);
        if(training>=0){const int id=1000000+skill;definitions.commanders[id]={{skill,-1,-1,-1}};u.commander=CommanderSnapshot{id,{},1,{-1,-1}};u.commander->training=training;}
        t.unit=u;
    }
    return position;
}

void compare_original(const char* catalog_path,const char* observations) {
    std::ifstream catalog_input(catalog_path);auto catalog=ew4::content::read_combat_catalog(catalog_input);
    auto& definitions=catalog.definitions;
    definitions.armies.clear();definitions.army_sets.clear();definitions.army_aliases.clear();
    definitions.terrain_type_by_id={{0,0},{1,1}};
    for(int type=0;type<22;++type)for(int grade=0;grade<3;++grade){
        const auto category=type<6?ArmyCategory::infantry:type<10?ArmyCategory::cavalry:type<14?ArmyCategory::artillery:type<18?ArmyCategory::navy:ArmyCategory::fort;
        const int index=type*3+grade;
        definitions.armies.push_back({type,category,grade,0,0,0,1,1,100+index,6,3});
        definitions.army_sets["fixture"][{type,grade}]={static_cast<std::size_t>(index)};
    }
    definitions.army_sets["others"]=definitions.army_sets["fixture"];
    std::ifstream input(observations);expect(input,"EW4-CARD-ACTION");require(read<int>(input)==1,"Unsupported observation version");
    expect(input,"CASES");const int count=read<int>(input);require(count>=47,"Incomplete card matrix");int successful=0;
    for(int case_index=0;case_index<count;++case_index){
        expect(input,"CASE");const int card=read<int>(input),variant=read<int>(input),transport=read<int>(input),pressure=read<int>(input),technology=read<int>(input),cooldown=read<int>(input);
        auto position=read_position(input,definitions,"BEFORE");auto& country=position.countries.at(0);
        country.transport_technology=transport;country.morale_pressure=pressure;country.army_technology.fill(technology);country.card_cooldowns[card]=cooldown;
        position.countries.at(1).morale_pressure=pressure;
        expect(input,"RESULT");const bool legal=read<int>(input)!=0,purchased=read<int>(input)!=0;
        auto expected=read_position(input,definitions,"AFTER");
        const std::string location="Card "+std::to_string(card)+" variant "+std::to_string(variant);
        require(can_place_card(position,definitions,0,card,4)==legal,location+" placement mismatch");
        const auto before=country.resources;
        const auto cost=card_cost(definitions,card,&position.tiles[4]);
        const bool playable=can_play_card(position,definitions,0,card,4);
        require(playable==(legal&&cooldown<=0&&before.money>=cost.money&&before.industry>=cost.industry&&before.food>=cost.food),location+" selection gate mismatch");
        const auto quote = quote_recruit(position, definitions, 0, card, 4);
        const bool recruitment = definitions.cards.at(card).kind == CardKind::recruit;
        require(quote.has_value() == (playable && recruitment), location+" recruitment quote mismatch");
        if (quote) require(quote->price == cost && quote->upkeep == 3, location+" recruitment terms mismatch");
        const auto result=execute_card_purchase(position,definitions,0,card,4);
        require(result.purchased==purchased,location+" purchase result mismatch");
        const auto actual_words=state_words(position),expected_words=state_words(expected);
        if(actual_words!=expected_words){
            std::size_t field=0;while(field<actual_words.size()&&field<expected_words.size()&&actual_words[field]==expected_words[field])++field;
            throw std::runtime_error(location+" settled field "+std::to_string(field)+" actual "+(field<actual_words.size()?std::to_string(actual_words[field]):"missing")+" expected "+(field<expected_words.size()?std::to_string(expected_words[field]):"missing"));
        }
        require(position.countries.at(0).card_cooldowns[card]==cooldown,location+" unexpectedly changed card cooldown");
        if(purchased){++successful;require(result.cost==cost,location+" reported debit mismatch");}
        else require(result.cost==ResourceAmounts{},location+" failed purchase reported debit");
    }
    expect(input,"END");std::string extra;require(!(input>>extra),"Trailing observation data");
    require(successful>100,"Purchase success branches were not covered");
    std::cout<<count<<" original placements and purchases matched; "<<successful<<" purchases settled\n";
}

void embedded() {
    CombatDefinitions definitions;
    definitions.cards[46]={CardKind::special,-1,0,40,0,0};
    definitions.cards[0]={CardKind::recruit,0,0,60,0,0};
    definitions.armies.push_back({0,ArmyCategory::infantry,0,1,2,0,1,1,100,6,3});
    definitions.construction_recruits[0]={{{0,0}}};
    CombatSnapshot position{{1,1},std::vector<CombatTileSnapshot>(1),{{0,{1,false,0}}}};
    auto& tile=position.tiles[0];tile.active=true;tile.country=0;
    tile.unit=CombatUnitSnapshot{0,50,100,0,0,0,{}};tile.unit->movement=4;
    position.countries.at(0).resources={100,0,0};position.countries.at(0).card_cooldowns[46]=2;
    require(!can_play_card(position,definitions,0,46,0),"Cooldown must block selection");
    require(execute_card_purchase(position,definitions,0,46,0).purchased,"Submitted original command does not recheck cooldown");
    require(position.tiles[0].unit->transported&&position.tiles[0].unit->movement==4,"Transport must not spend movement");
    require(position.countries.at(0).resources.money==60,"Transport must debit once");
    require(!execute_card_purchase(position,definitions,0,46,0).purchased,"Transport cannot repeat");
    require(position.countries.at(0).resources.money==60,"Rejected repeat changed money");
    position.tiles[0].unit.reset();position.tiles[0].construction=ConstructionSnapshot{0,1};
    bool rejected=false;try{execute_card_purchase(position,definitions,0,0,0);}catch(const std::invalid_argument&){rejected=true;}
    require(rejected&&!position.tiles[0].unit&&position.countries.at(0).resources.money==60,"Missing content must fail without partial purchase");
    definitions.army_sets["others"][{0,0}]={0};
    definitions.terrain_type_by_id[0]=0;
    position.countries.at(0).territory_order={0};
    position.countries.at(0).resources={1000,0,100};
    position.countries.at(0).army_technology[0]=2;
    position.countries.at(0).transport_technology=1;
    const auto offer = quote_recruit(position, definitions, 0, 0, 0);
    require(offer && offer->price == ResourceAmounts{60,0,0} && offer->upkeep == 3,
            "Classic recruit price and upkeep differ");
    require(execute_card_purchase(position,definitions,0,0,0).purchased,"Recruitment failed");
    require(position.tiles[0].unit->strength==100&&position.tiles[0].unit->veteran_level==2
            &&position.tiles[0].unit->transported&&position.tiles[0].unit->attack_blocked
            &&position.tiles[0].unit->movement==0,"Recruitment technology/action state lost");
    definitions.construction_income[0]={{3,0,0}};
    position.tiles[0].construction->used=true;
    position.countries.at(0).turn_flag78=true;
    const auto next=begin_country_turn(position,definitions,0,2);
    require(next.food_consumed==3&&next.income.money==3&&position.countries.at(0).resources.money==943
            &&position.countries.at(0).resources.food==97,"New unit was not consumed by country economy");
    require(position.tiles[0].unit->movement==6&&!position.tiles[0].unit->attack_blocked
            &&!position.tiles[0].construction->used&&!position.countries.at(0).turn_flag78,
            "Purchased unit/building did not participate in the next country turn");
}
}
int main(int argc,char** argv) {
    try {if(argc==1)embedded();else if(argc==3)compare_original(argv[1],argv[2]);else throw std::invalid_argument("Usage: card-action-test [catalog observations]");}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}return 0;
}
