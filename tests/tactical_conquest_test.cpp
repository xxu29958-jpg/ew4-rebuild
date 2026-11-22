#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/new_game.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include "runtime/battle_messages.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <queue>
#include <set>
#include <iostream>
#include <map>
#include <sstream>

namespace {
using namespace ew4;
using namespace rules;
void expect(bool condition, const char* problem) {
    if (!condition) throw std::runtime_error(problem);
}

void test_objectives(runtime::GameState game, int player, bool win) {
    auto& position = game.position;
    const int group = position.countries.at(player).relationship_group;
    int recipient = player;
    if (!win) {
        for (const auto& [id, country] : position.countries)
            if (country.relationship_group != group) { recipient = id; break; }
    }
    for (int id = 0; id < position.grid.tile_count(); ++id) {
        const auto& tile = position.tiles.at(id);
        if (!battle_objective_markers(tile).area) continue;
        const bool allied = position.countries.at(*tile.country).relationship_group == group;
        if (allied != win) change_territory_owner(position, id, recipient);
    }
    expect(refresh_battle_result(position, game.battle) && game.battle.player_won == win,
           "Taking or losing the final coalition flag must settle the scenario");
}

void acknowledge(runtime::GameState& game, const CombatDefinitions& defs) {
    while (game.turn.prompt != TurnPrompt::none)
        acknowledge_turn_prompt(game.position,defs,game.battle,game.turn,game.battle_random);
}

// In this controlled route other countries hold position. The normal scheduler
// still charges food, grants income, recovers units and applies reserve orders.
void next_player_turn(runtime::GameState& game, const CombatDefinitions& defs, int player) {
    do {
        acknowledge(game,defs);
        advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
    } while (game.turn.current_country != player);
    acknowledge(game,defs);
}

void move(runtime::GameState& game, const CombatDefinitions& defs, int source, int destination) {
    const auto result = execute_movement(game.position,defs,game.turn.current_country,source,destination,
        game.battle,game.battle_random,game.platform_random,false,&game.headquarters);
    if(result.status!=MovementStatus::applied)
        throw std::runtime_error("Movement rejected from "+std::to_string(source)+" to "+std::to_string(destination)+" status="+std::to_string(static_cast<int>(result.status))+
                                 " food="+std::to_string(game.position.countries.at(game.turn.current_country).resources.food));
}

void fire(runtime::GameState& game, const CombatDefinitions& defs, int source, int target) {
    const auto result = execute_attack(game.position,defs,{game.turn.current_country,source,target},game.battle,
                                       game.headquarters,game.battle_random,game.platform_random);
    expect(result.status == AttackStatus::applied, "Expected legal fire on the live map");
}

void test_historical_cities(const runtime::GameState& game) {
    const auto& tiles = game.position.tiles;
    const auto expect_city = [&](int id, std::optional<int> country, int kind, int capital) {
        const auto& tile = tiles.at(id);
        expect(tile.country == country && tile.construction && tile.construction->type == kind &&
               tile.construction->capital_id == capital, "Incorrect 1805 settlement or allegiance");
    };
    expect_city(2074, 4, 0, 9);       // Saint Petersburg
    expect_city(3375, 4, 0, -1);      // Moscow
    expect_city(4847, 5, 0, 2);      // The Hague
    expect_city(4848, 5, 0, -1);     // Amsterdam
    expect_city(19604, 1, 0, -1);     // Calcutta
    expect_city(20321, 3, 3, -1);     // Veracruz
    expect_city(11272, 8, 0, -1);     // New York, United States
    expect_city(9393, std::nullopt, 0, -1);  // Florence, Kingdom of Etruria
    expect_city(26752, std::nullopt, 0, -1); // Yogyakarta court
    expect_city(1849, 10, 0, -1);           // Abo, still in the Swedish realm
    expect_city(16435, 8, 0, -1);           // New Orleans after the 1803 transfer
    expect_city(29926, 5, 0, -1);           // Cape under the Batavian administration
    expect_city(8089, 0, 0, -1);            // Geneva, French department of Leman
    expect_city(17650, 1, 0, -1);           // Delhi after the Company's victory in 1803
    expect(tiles.at(13812).construction->level == 2 &&
           tiles.at(14460).construction->level > 2,
           "Domain revenue at Kanazawa and the Osaka treasury must stay distinct");
    const auto& grid=game.position.grid;
    expect(grid.distance(6572,9817)==15 && grid.distance(6572,8304)==8,
           "France must retain campaign-scale distances from Paris to Toulon and Lyon");
}

// Compare the same one-step march with and without the scenario bridge.
void test_river_approach(runtime::GameState game,const CombatDefinitions& defs,int from,int side) {
    auto& p=game.position;
    const int to=p.grid.neighbors(from).at(side);
    const auto foot=p.tiles.at(6800).unit;
    expect(foot.has_value(),"Missing infantry for the bridge approach");
    for (const auto [source,target]:{std::pair{from,to},std::pair{to,from}}) {
        auto survey=p;
        for (int tile=0;tile<survey.grid.tile_count();++tile)
            if (tile!=source && tile!=target) survey.tiles.at(tile).terrain_id=1;
        survey.tiles.at(source).unit=foot;
        survey.tiles.at(source).unit->transported=false;
        auto& bank=survey.tiles.at(target);
        bank.unit.reset();
        auto arrival=[&] {
            const auto search=query_movement(survey,defs,source,{game.turn.current_country,false,12});
            const auto landing=std::find_if(search.nodes.begin(),search.nodes.end(),[&](const auto& n){return n.tile==target;});
            expect(landing!=search.nodes.end(),"Expected a legal march to the opposite bank");
            return landing->remaining;
        };
        expect(arrival()>0,"The built bridge must preserve marching range");
        bank.bridge_edges={};
        expect(arrival()==0,"An unbridged river must expend the march");
    }
}

void test_fast_forward(runtime::GameState game,const CombatDefinitions& defs) {
    acknowledge(game,defs);
    advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
    acknowledge(game,defs);
    auto show=game;
    for (int phase=0;phase<120;++phase) {
        if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); acknowledge(show,defs); }
        if (!game.position.countries.at(game.turn.current_country).ai_controlled || game.battle.player_won) break;
        const auto count=runtime::advance_computer_batch(game,defs,AiPolicy::enhanced,12);
        for (int step=0;step<count;++step) {
            expect(!runtime::present_country_elimination(show),"Animated play found an earlier elimination");
            runtime::advance_computer_play(show,defs,AiPolicy::enhanced);
        }
        if (game.turn.prompt==TurnPrompt::country_eliminated) runtime::present_country_elimination(show);
        expect(game==show,"Fast-forward changed the world or one of its random streams");
    }
    expect(game.battle.round>1 && !game.position.countries.at(game.turn.current_country).ai_controlled,
           "Fast-forward failed to return control to the player");
}

runtime::GameState two_country_field(int width, int rows, std::vector<int> centers) {
    runtime::GameState initial{};
    auto& board = initial.position;
    board.grid = {width,rows};
    board.tiles.resize(width*rows);
    initial.bounds = {0,0,width,rows};
    initial.battle.game_mode = 2;
    initial.battle.victory_mode = 1;
    initial.battle.round_limit = 100;
    initial.battle.command_centers = std::move(centers);
    initial.content_id="two-country-world";
    initial.turn.current_country=0;
    board.ruleset = BattleRuleset::steady;
    board.countries.emplace(0,CombatCountrySnapshot{1,false,0});
    board.countries.emplace(1,CombatCountrySnapshot{2,true,0});
    for (auto& [id,nation] : board.countries) {
        nation.name = nation.army_country_name = id == 0 ? "fra" : "gbr";
        nation.survival_mode = 2;
        nation.resources = {2000,2000,2000};
    }
    return initial;
}

void station_unit(CombatSnapshot& board,const CombatDefinitions& defs,int country,int tile,int army) {
    change_territory_owner(board,tile,country);
    const auto profile = find_army(defs,board.countries.at(country).army_country_name,army,0);
    expect(profile,"Missing army definition for the field scenario");
    const auto& type=defs.armies.at(profile->definition_index);
    CombatUnitSnapshot unit{profile->definition_index,type.base_strength,type.base_strength,0,0,0,{}};
    unit.identity=allocate_unit_identity(board);
    unit.movement=type.movement;
    board.tiles[tile].unit=unit;
}

// A coastal fragment of the world rules: one stranded British fort, a stocked treasury,
// empty coast and a French ship. The only difference on the second branch is a player move.
void test_isolated_coast(const CombatDefinitions& defs) {
    constexpr int width = 26, rows = 5, shore = width, ship_origin = 3*width+17, approach = 3*width+14;
    auto initial=two_country_field(width,rows,{shore,ship_origin});
    auto& board=initial.position;
    for (int id=0; id<width*rows; ++id) {
        auto& tile=board.tiles[id];
        tile.active=true;
        tile.terrain_id=id/width<2 ? 0 : 1;
        tile.movement_cost=1;
        if (tile.terrain_id == 0 && id%width < 14) change_territory_owner(board,id,1);
    }
    station_unit(board,defs,0,ship_origin,15);
    station_unit(board,defs,1,shore,21);
    begin_battle_turn(board,defs,initial.battle,initial.turn,initial.battle_random);
    auto invaded=initial;
    acknowledge(invaded,defs);
    move(invaded,defs,ship_origin,approach);
    auto play = [&](runtime::GameState game) {
        for (int step=0; game.battle.round<=40 && !game.battle.player_won; ++step) {
            expect(step<5000,"Coast defense did not release the turn");
            if (game.turn.prompt!=TurnPrompt::none) acknowledge(game,defs);
            else if (game.turn.current_country==0)
                advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
            else runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
        }
        return game;
    };
    const auto quiet=play(initial), active=play(invaded);
    expect(quiet.position.next_unit_identity==initial.position.next_unit_identity,
           "A country with no recruitment sites spent its reserve on an empty coastline");
    expect(active.position.next_unit_identity>initial.position.next_unit_identity &&
           active.position.countries.at(1).resources.money<quiet.position.countries.at(1).resources.money,
           "A player sailing into the coastal pocket failed to draw funded defense");
    bool gun_in_range=false;
    for (int tile : active.position.countries.at(1).territory_order)
        if (tile!=shore && active.position.tiles[tile].unit && active.position.grid.distance(tile,approach)<=4)
            gun_in_range=true;
    expect(gun_in_range,"Coastal fort was funded away from the player's fleet");
    std::cout << "Coast defense after the player's approach: new forts "
              << active.position.next_unit_identity-initial.position.next_unit_identity << ", treasury "
              << active.position.countries.at(1).resources.money << ", unapproached treasury "
              << quiet.position.countries.at(1).resources.money << '\n';
}

void test_rebuild_after_losing_field_army(const CombatDefinitions& defs) {
    constexpr int width=26, rows=7, rear=3*width+2, market=3*width+12;
    constexpr int cavalry=3*width+18, approach=3*width+16;
    auto opening=two_country_field(width,rows,{rear,market,cavalry});
    opening.platform_random=PlatformRandom(2);
    auto& board=opening.position;
    for (int id=0;id<width*rows;++id) {
        auto& tile=board.tiles[id];
        tile.active=true;
        tile.terrain_id=0;
        tile.movement_cost=1;
        change_territory_owner(board,id,id%width<16 ? 1 : 0);
    }
    board.tiles[rear].construction=ConstructionSnapshot{0,1};
    board.tiles[market].construction=ConstructionSnapshot{0,1};
    board.tiles[market-1].construction=ConstructionSnapshot{4,2};
    station_unit(board,defs,0,cavalry,6);
    board.countries.at(1).resources={100,0,40};
    begin_battle_turn(board,defs,opening.battle,opening.turn,opening.battle_random);
    acknowledge(opening,defs);

    enum class Choice { wait, advance, empty_treasury, existing_purchase };
    for (const auto choice : {Choice::wait,Choice::advance,Choice::empty_treasury,Choice::existing_purchase}) {
        auto game=opening;
        // At this seed normal production already orders a militia in the rear city.
        if (choice==Choice::existing_purchase) game.platform_random=PlatformRandom(1);
        if (choice==Choice::advance) {
            execute_movement(game.position,defs,0,cavalry,approach,game.battle,game.battle_random,
                             game.platform_random,true,&game.headquarters);
            expect(game.position.tiles[approach].unit.has_value(),"French cavalry did not approach the market");
        }
        if (choice==Choice::empty_treasury) game.position.countries.at(1).resources.money=0;
        advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
        acknowledge(game,defs);
        const int expected=choice==Choice::advance || choice==Choice::existing_purchase ? rear : market;
        bool recruited=false;
        for (int step=0;game.turn.current_country==1 && !game.battle.player_won;++step) {
            expect(step<100,"Recovering country failed to return the turn");
            if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
            const auto before=game.position.countries.at(1).resources;
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action || !std::holds_alternative<CardPurchaseResult>(tick.action->action)) continue;
            const auto& purchase=std::get<CardPurchaseResult>(tick.action->action);
            if (!purchase.recruited) continue;
            const auto& nation=game.position.countries.at(1);
            expect(!recruited && choice!=Choice::empty_treasury && tick.action->command.target==expected,
                   "Recruitment failed to move from the productive market when its approach was threatened");
            if (choice!=Choice::existing_purchase)
                expect(nation.front.mission==FrontMission::regroup && nation.front.target==expected,
                       "The purchased recovery force had no theater order for its city");
            expect(nation.resources.money==before.money-60 && game.position.tiles[expected].unit->strength==60,
                   "Recovery did not spend the treasury on one actual militia");
            const auto bytes=persistence::encode_game_save(game,1,defs);
            auto restored=persistence::decode_game_save(bytes,game.content_id,defs).state;
            expect(restored==game,"Recovery order, treasury or recruited unit changed on reload");
            game=std::move(restored);
            recruited=true;
        }
        expect(recruited==(choice!=Choice::empty_treasury),"An affordable recovery turn or its budget limit was lost");
    }
}

void test_field_march_through_a_pass(const CombatDefinitions& defs) {
    constexpr int width=26, rows=7, camp=4*width+4, ford=3*width+4;
    constexpr int siding=2*width+4, town=4*width+22;
    auto game=two_country_field(width,rows,{camp,town});
    auto& board=game.position;
    board.countries.at(0).relationship_group=board.countries.at(1).relationship_group;
    auto& enemy=board.countries.emplace(2,CombatCountrySnapshot{1,true,0}).first->second;
    enemy.name=enemy.army_country_name="aus";
    enemy.survival_mode=2;
    for (auto& [id,nation]:board.countries) nation.resources={0,0,4000};
    for (auto& tile:board.tiles) tile.active=false;
    const auto open=[&](int id) {
        board.tiles[id].active=true;
        board.tiles[id].terrain_id=0;
        board.tiles[id].movement_cost=1;
        change_territory_owner(board,id,1);
    };
    // The blind end south of camp is as close to the town as the ford to the north.
    for (int id:{camp,5*width+4,ford,siding,3*width+21,town}) open(id);
    for (int col=5;col<=21;++col) open(2*width+col);
    board.tiles[ford].river_edges=1U<<2; // entering from camp consumes the march
    board.tiles[camp].river_edges=1U<<5;
    change_territory_owner(board,town,2);
    board.tiles[town].construction=ConstructionSnapshot{0,1};
    station_unit(board,defs,0,ford,6);
    station_unit(board,defs,1,camp,6);
    const auto marcher=board.tiles[camp].unit->identity;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    bool cleared=false, crossed=false;
    for (int step=0;step<1200 && game.battle.round<=18 && !game.battle.player_won;++step) {
        if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
        if (game.turn.current_country!=1) {
            if (game.turn.current_country==0 && !cleared && game.battle.round>=4) {
                move(game,defs,ford,siding);
                cleared=true;
            }
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
            continue;
        }
        const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
        if (!tick.action) continue;
        const auto& cmd=tick.action->command;
        if (cmd.kind!=AiCommandKind::move || cmd.source==cmd.target) continue;
        const auto& unit=board.tiles[cmd.target].unit;
        if (!unit || unit->identity!=marcher) continue;
        expect(cleared,"The field army marched back and forth while its only ford was occupied");
        if (!crossed) {
            expect(cmd.source==camp && cmd.target==ford,"The army missed the reopened river crossing");
            const auto bytes=persistence::encode_game_save(game,1,defs);
            auto restored=persistence::decode_game_save(bytes,game.content_id,defs).state;
            expect(restored==game,"The march or its random state changed at the ford on reload");
            game=std::move(restored);
            crossed=true;
        }
        if (cmd.target==town && board.tiles[town].country==1) {
            std::cout << "The allied player cleared the ford on turn 4; the field army occupied the town on turn "
                      << game.battle.round << '\n';
            return;
        }
    }
    throw std::runtime_error("The original field army never occupied the town beyond the reopened pass");
}

void test_fleet_reacts_to_a_coastal_raid(const CombatDefinitions& defs, bool home_port) {
    constexpr int width=48, rows=14, anchorage=width+4;
    constexpr int city=12*width+42, raider=6*width+19, coast=2*width+19;
    auto game=two_country_field(width,rows,{anchorage,city});
    auto& board=game.position;
    for (int tile=0;tile<board.grid.tile_count();++tile) {
        board.tiles[tile].active=true;
        board.tiles[tile].terrain_id=tile/width<2 ? 1 : 0;
        board.tiles[tile].movement_cost=1;
    }
    for (auto& [id,nation]:board.countries) nation.resources={0,0,4000};
    change_territory_owner(board,city,0);
    board.tiles[city].construction=ConstructionSnapshot{0,2};
    station_unit(board,defs,0,raider,6);
    station_unit(board,defs,1,anchorage,15);
    if (home_port) board.tiles[anchorage].construction=ConstructionSnapshot{3,3};
    const auto ship=board.tiles[anchorage].unit->identity;
    const int raider_strength=board.tiles[raider].unit->strength;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    bool raid=false, sailed=false;
    for (int step=0;step<1800 && game.battle.round<=15 && !game.battle.player_won;++step) {
        if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
        if (game.turn.current_country==0) {
            if (!raid && game.battle.round>=4) {
                expect(board.tiles[anchorage].unit && board.tiles[anchorage].unit->identity==ship,
                       "The fleet left its anchorage while every opponent was inland");
                move(game,defs,raider,coast);
                raid=true;
            }
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
            continue;
        }
        const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
        if (!tick.action) continue;
        const auto& cmd=tick.action->command;
        if (cmd.kind==AiCommandKind::move && cmd.source!=cmd.target && board.tiles[cmd.target].unit &&
            board.tiles[cmd.target].unit->identity==ship) {
            expect(raid,"An unassigned ship was sent to claim empty water");
            if (!sailed) {
                const auto bytes=persistence::encode_game_save(game,1,defs);
                game=persistence::decode_game_save(bytes,game.content_id,defs).state;
                sailed=true;
            }
        }
        if (sailed && cmd.target==coast && std::holds_alternative<AttackResult>(tick.action->action) &&
            board.tiles[cmd.source].unit && board.tiles[cmd.source].unit->identity==ship &&
            (!board.tiles[coast].unit || board.tiles[coast].unit->strength<raider_strength)) return;
    }
    throw std::runtime_error("The reserve ship never reached firing range of the player's coastal raid");
}

void test_moving_fleet_objective(const CombatDefinitions& defs) {
    constexpr int width=40, rows=15, hunter=11*width+3, original=11*width+35, destination=original+2;
    auto game=two_country_field(width,rows,{hunter,original});
    auto& board=game.position;
    for (int id=0;id<board.grid.tile_count();++id) {
        auto& tile=board.tiles[id];
        tile.active=id%width!=18 || id/width<=1;
        tile.terrain_id=1;
        tile.movement_cost=1;
    }
    for (auto& [id,nation]:board.countries) nation.resources={0,0,4000};
    station_unit(board,defs,0,original,15);
    station_unit(board,defs,1,hunter,17);
    const auto pursuer=board.tiles[hunter].unit->identity;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    bool relocated=false, crossed=false;
    for (int step=0;step<3500 && game.battle.round<=40 && !game.battle.player_won;++step) {
        if (game.turn.prompt!=TurnPrompt::none) {
            acknowledge(game,defs);
        } else if (game.turn.current_country==0) {
            if (!relocated && game.battle.round>=3) {
                move(game,defs,original,destination);
                relocated=true;
            }
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
        } else {
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action) continue;
            const auto& command=tick.action->command;
            if (command.kind==AiCommandKind::move) {
                const auto& unit=board.tiles[command.target].unit;
                if (!crossed && unit && unit->identity==pursuer && command.target%width>=19) {
                    const auto bytes=persistence::encode_game_save(game,1,defs);
                    game=persistence::decode_game_save(bytes,game.content_id,defs).state;
                    crossed=true;
                }
            }
            if (relocated && crossed && command.target==destination &&
                std::holds_alternative<AttackResult>(tick.action->action)) {
                const auto& actor=board.tiles[command.source].unit;
                const int damage=std::get<AttackResult>(tick.action->action).main_damage.damage_to_defender;
                if (actor && actor->identity==pursuer && damage>0) {
                    std::cout << "Resumed fleet reached the relocated ship in round " << game.battle.round
                              << " and dealt " << damage << " damage\n";
                    return;
                }
            }
        }
    }
    throw std::runtime_error("The fleet did not pass the shoal and damage the player's relocated ship after resuming");
}

void test_rebuild_from_last_port(const CombatDefinitions& defs) {
    constexpr int width=18, rows=3, port=width+1, enemy=width+16;
    auto game=two_country_field(width,rows,{port,enemy});
    auto& board=game.position;
    for (auto& tile : board.tiles) { tile.active=true; tile.terrain_id=1; tile.movement_cost=1; }
    change_territory_owner(board,port,1);
    board.tiles[port].construction=ConstructionSnapshot{3,2};
    station_unit(board,defs,0,enemy,15);
    board.countries.at(1).resources={400,150,120};
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    acknowledge(game,defs);
    advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    acknowledge(game,defs);
    const auto treasury=board.countries.at(1).resources;
    for (int step=0;game.turn.current_country==1 && !game.battle.player_won;++step) {
        expect(step<120,"Last-port recovery failed to return control to the player");
        if (game.turn.prompt!=TurnPrompt::none) acknowledge(game,defs);
        else runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
    }
    const auto& fleet=board.tiles[port].unit;
    expect(fleet && defs.armies.at(fleet->definition_index).category==ArmyCategory::navy &&
           board.countries.at(1).resources.money<treasury.money,
           "A solvent island with only its harbour could not pay for a fleet");
}

void test_crowded_fleet_approach(const CombatDefinitions& defs) {
    constexpr int width=17, target=5*width+11, escort=target-5;
    auto game=two_country_field(width,11,{escort,target});
    auto& board=game.position;
    for (auto& tile:board.tiles) {
        tile.active=true;
        tile.terrain_id=1;
        tile.movement_cost=1;
    }
    for (auto& [id,nation]:board.countries) nation.resources={0,0,4000};
    station_unit(board,defs,0,target,16);
    station_unit(board,defs,1,escort,17);
    const auto ship=board.tiles[escort].unit->identity;
    for (int tile=0;tile<board.grid.tile_count();++tile) {
        const int range=board.grid.distance(tile,target);
        if (range==0 || range>2) continue;
        station_unit(board,defs,1,tile,0);
        board.tiles[tile].unit->transported=true;
    }
    std::set<int> vacated;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    for (int step=0;step<3000 && game.battle.round<=10 && !game.battle.player_won;++step) {
        if (game.turn.prompt!=TurnPrompt::none) acknowledge(game,defs);
        else if (game.turn.current_country==0)
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
        else {
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action) continue;
            const auto& command=tick.action->command;
            if (command.kind==AiCommandKind::move && board.grid.distance(command.source,target)<=2 &&
                board.grid.distance(command.target,target)>2) {
                const auto& moved=board.tiles[command.target].unit;
                if (moved && moved->transported) vacated.insert(command.source);
            }
            if (command.target!=target || !vacated.contains(command.source) ||
                !std::holds_alternative<AttackResult>(tick.action->action)) continue;
            const auto& actor=board.tiles[command.source].unit;
            const auto damage=std::get<AttackResult>(tick.action->action).main_damage.damage_to_defender;
            if (actor && actor->identity==ship && damage>0) {
                std::cout<<"Escort fired from a transport's vacated hex in round "<<game.battle.round
                         <<" for "<<damage<<" damage\n";
                return;
            }
        }
    }
    throw std::runtime_error("The escort never fired from an approach vacated by a transport");
}

void test_overseas_expedition(const CombatDefinitions& defs,int ship_type) {
    constexpr int width=40, rows=15, landing=11*width+35, embarkation=11*width+2, fleet=10*width+3;
    auto game=two_country_field(width,rows,{embarkation,landing});
    auto& board=game.position;
    for (int id=0;id<board.grid.tile_count();++id) {
        auto& tile=board.tiles[id];
        // A northward passage is the only legal way around the shoal between the coasts.
        tile.active=id%width!=18 || id/width<=1;
        tile.movement_cost=1;
        tile.terrain_id=id%width<=2 || id%width>=35 ? 0 : 1;
        if (tile.terrain_id==0) change_territory_owner(board,id,id%width<=2 ? 1 : 0);
    }
    if (ship_type==17) board.tiles[landing].construction=ConstructionSnapshot{0,2};
    for (auto& [id,nation]:board.countries) {
        nation.resources={0,0,4000};
        nation.army_technology.fill(-1);
    }
    station_unit(board,defs,1,embarkation,0);
    board.tiles[embarkation].unit->transported=true;
    station_unit(board,defs,1,fleet,ship_type);
    station_unit(board,defs,0,landing,21);
    const auto soldier=board.tiles[embarkation].unit->identity;
    const auto ship=board.tiles[fleet].unit->identity;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    bool resumed=false,ship_fired=false,landed=false;
    for (int step=0;step<3500 && game.battle.round<=40 && !game.battle.player_won;++step) {
        if (game.turn.prompt!=TurnPrompt::none) acknowledge(game,defs);
        else if (game.turn.current_country==0) {
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
        }
        else {
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (tick.action && tick.action->command.target==landing && std::holds_alternative<AttackResult>(tick.action->action)) {
                const auto& shot=std::get<AttackResult>(tick.action->action);
                const auto& actor=board.tiles[tick.action->command.source].unit;
                if (shot.main_damage.damage_to_defender>0 && actor && actor->identity==ship) ship_fired=true;
            }
        }
        bool crossed=false;
        for (int tile:board.countries.at(1).territory_order) {
            const auto& unit=board.tiles[tile].unit;
            if (!unit || unit->identity!=soldier) continue;
            if (board.tiles[tile].terrain_id==1 && tile%width>=12) crossed=true;
            if (board.tiles[tile].terrain_id!=1 && tile%width>=35) landed=true;
        }
        const auto& city=board.tiles[landing];
        if (city.country==1 && city.unit && city.unit->identity==soldier) break;
        if (!resumed && crossed) {
            const auto bytes=persistence::encode_game_save(game,1,defs);
            auto restored=persistence::decode_game_save(bytes,game.content_id,defs).state;
            expect(restored==game,"Cold restore lost the expedition in transit");
            game=std::move(restored);
            resumed=true;
        }
    }
    const auto& occupied=board.tiles[landing];
    std::cout << "Expedition ship " << ship_type << " round " << game.battle.round << ", mid-ocean restore " << resumed
              << ", fleet fired on shore " << ship_fired << ", landing occupied "
              << (occupied.country==1 && occupied.unit && occupied.unit->identity==soldier) << '\n';
    expect(resumed,"The embarked formation failed to cross open water and resume its voyage");
    expect(ship_fired,"The assigned fleet failed to fire on the defended shore");
    expect(landed,"The original embarked formation failed to land on the defended island");
    if (ship_type==17)
        expect(occupied.country==1 && occupied.unit && occupied.unit->identity==soldier,
               "The original embarked formation failed to occupy the city after the heavy fleet attacked");
}

// Real dispatch, a player's intervening march, the opposing turn, and eventual issue.
void test_interrupted_convoy(const CombatDefinitions& defs) {
    constexpr int width=13, depot=2*width, gun=depot+10, link=depot+6, raider=width+6, city=depot+12;
    auto opening=two_country_field(width,5,{depot,city});
    auto& board=opening.position;
    for (int id=0;id<board.grid.tile_count();++id) {
        auto& tile=board.tiles[id];
        tile.active=true;
        tile.terrain_id=(id/width==2 || id==raider) ? 0 : 1;
        tile.movement_cost=1;
        if (id/width==2) change_territory_owner(board,id,id<city ? 1 : 0);
    }
    board.tiles[depot].construction=ConstructionSnapshot{0,3};
    board.tiles[city].construction=ConstructionSnapshot{0,2};
    board.countries.at(1).resources={0,0,300};
    board.countries.at(1).army_technology.fill(-1);
    station_unit(board,defs,0,raider,0);
    board.tiles[raider].unit->strength=1;
    station_unit(board,defs,1,depot+4,4);
    station_unit(board,defs,1,gun,10);
    board.tiles[gun].unit->behavior=3;
    const auto recipient=board.tiles[gun].unit->identity;
    constexpr auto carriage=OrdnanceId::gribeauval_carriage;
    ++board.depots[depot].stock.at(static_cast<int>(carriage));
    expect(dispatch_equipment(board,defs,1,gun,carriage),"Expected a legal convoy to the field battery");
    begin_battle_turn(board,defs,opening.battle,opening.turn,opening.battle_random);
    acknowledge(opening,defs);
    auto cut=opening, open=opening;
    move(cut,defs,raider,link);
    auto enemy_turn=[&](runtime::GameState& game) {
        advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
        acknowledge(game,defs);
        expect(game.turn.current_country==1,"Expected the supplying country's turn");
        runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
    };
    enemy_turn(open);
    enemy_turn(cut);
    expect(open.position.consignments.at(0).tile!=depot && open.position.countries.at(1).front.mission!=FrontMission::restore_supply,
           "Unopposed cargo must advance without a restoration order");
    expect(cut.position.consignments.at(0).tile==depot && interrupted_link(cut.position,cut.position.consignments.at(0))==link &&
           cut.position.countries.at(1).front.mission==FrontMission::restore_supply &&
           cut.position.countries.at(1).front.target==link,"The player's cut must halt the shipment and redirect the enemy");
    auto bytes=persistence::encode_game_save(cut,1,defs);
    auto resumed=persistence::decode_game_save(bytes,cut.content_id,defs).state;
    expect(resumed==cut,"Cold restore lost the blocked route or the outstanding relief order");
    bool reopened=false,issued=false;
    for (int i=0;i<350 && !resumed.battle.player_won && !issued;++i) {
        if (resumed.turn.prompt!=TurnPrompt::none) acknowledge(resumed,defs);
        else if (resumed.turn.current_country==0)
            advance_battle_turn(resumed.position,defs,resumed.battle,resumed.turn,resumed.battle_random);
        else runtime::advance_computer_play(resumed,defs,AiPolicy::enhanced);
        reopened |= resumed.position.tiles[link].country==1;
        for (int id:resumed.position.countries.at(1).territory_order) {
            const auto& unit=resumed.position.tiles[id].unit;
            if (unit && unit->identity==recipient && unit->equipment==carriage) issued=true;
        }
    }
    expect(reopened && issued && resumed.position.consignments.empty(),
           "The relief order must restore control and deliver the original cargo to its recipient");
}

void test_army_cut_off_from_grain(const CombatDefinitions& defs) {
    constexpr int width=16, market=width+4, city=width+13, field=width+10;
    auto opening=two_country_field(width,3,{market,city});
    auto& board=opening.position;
    for (int i=0;i<board.grid.tile_count();++i) {
        board.tiles[i].active=true;
        board.tiles[i].terrain_id=0;
        board.tiles[i].movement_cost=1;
        change_territory_owner(board,i,i%width<4 ? 0 : 1);
    }
    board.tiles[market].construction=ConstructionSnapshot{0,1};
    board.tiles[market].construction->facility=1;
    board.tiles[city].construction=ConstructionSnapshot{0,1};
    station_unit(board,defs,0,market-2,6);
    station_unit(board,defs,0,field-1,0);
    station_unit(board,defs,1,field,0);
    const auto soldier=board.tiles[field].unit->identity;
    const int opposing_strength=board.tiles[field-1].unit->strength;
    auto& nation=board.countries.at(1);
    nation.resources={80,30,0};
    nation.army_technology.fill(-1);
    begin_battle_turn(board,defs,opening.battle,opening.turn,opening.battle_random);
    acknowledge(opening,defs);
    next_player_turn(opening,defs,0);
    for (bool cut : {false,true}) {
        auto game=opening;
        if (cut) move(game,defs,market-2,market);
        bool paid=false,acted=false;
        for (int step=0;step<500 && !acted && !game.battle.player_won;++step) {
            if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
            if (game.turn.current_country==0) {
                advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
                continue;
            }
            const auto before=game.position.countries.at(1).resources;
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action) continue;
            const auto& command=tick.action->command;
            const auto& country=game.position.countries.at(1);
            if (!paid && (command.kind==AiCommandKind::trade || command.kind==AiCommandKind::reform)) {
                if (cut) {
                    expect(command.kind==AiCommandKind::reform && command.target==city &&
                           country.resources.money==before.money-75 && country.resources.industry==before.industry-25 &&
                           country.resources.food==0 && country_income(game.position,defs,1).food==6 &&
                           game.position.tiles[field].unit->morale==-3,
                           "A cut-off army must pay for domestic production and await its first harvest");
                } else {
                    expect(command.kind==AiCommandKind::trade && command.target==market &&
                           country.resources.money==before.money-30 && country.resources.food==before.food+50 &&
                           country.reform_level(ReformTrack::admin_mob)==0,
                           "An open market must deliver the available grain at its quoted price");
                }
                paid=true;
                const auto bytes=persistence::encode_game_save(game,1,defs);
                game=persistence::decode_game_save(bytes,game.content_id,defs).state;
            } else if (paid && country.last_food_paid>0 && command.source==field) {
                if (command.kind==AiCommandKind::move) {
                    const auto& destination=game.position.tiles.at(command.target).unit;
                    acted=command.target!=field && destination && destination->identity==soldier;
                } else if (command.target==field-1 &&
                           (command.kind==AiCommandKind::attack || command.kind==AiCommandKind::steady_attack)) {
                    const auto& enemy=game.position.tiles.at(field-1).unit;
                    acted=!enemy || enemy->strength<opposing_strength;
                }
            }
        }
        expect(paid && acted,"The next ration settlement must return the existing formation to action");
    }
}

void test_reserve_response(const CombatDefinitions& defs) {
    constexpr int width=25, row=3*width;
    constexpr int city=row+6, field=row+10, objective=row+20, raider=row+1;
    auto initial=two_country_field(width,7,{city,objective});
    auto& board=initial.position;
    for (int tile=0;tile<board.grid.tile_count();++tile) {
        auto& site=board.tiles[tile];
        site.active=true;
        site.terrain_id=0;
        site.movement_cost=1;
        change_territory_owner(board,tile,tile%width>=5 && tile%width<20 ? 1 : 0);
    }
    board.tiles[city].construction=ConstructionSnapshot{0,2};
    board.tiles[objective].construction=ConstructionSnapshot{0,4};
    board.tiles[objective].objective=1;
    for (auto& [id,nation]:board.countries) {
        nation.resources={0,0,300};
        nation.army_technology.fill(-1);
    }
    station_unit(board,defs,0,raider,6);
    station_unit(board,defs,0,objective,0);
    station_unit(board,defs,1,field,6);
    station_unit(board,defs,1,objective-1,0);
    station_unit(board,defs,1,objective-2,10);
    const auto reserve=board.tiles[field].unit->identity;
    const int defenders=board.tiles[objective].unit->strength;
    begin_battle_turn(board,defs,initial.battle,initial.turn,initial.battle_random);
    acknowledge(initial,defs);
    auto threatened=initial;
    move(threatened,defs,raider,row+4);
    auto play_enemy=[&](runtime::GameState game, bool resume_handover=false) {
        advance_battle_turn(game.position,defs,game.battle,game.turn,game.battle_random);
        acknowledge(game,defs);
        for (int step=0;game.turn.current_country==1 && !game.battle.player_won;++step) {
            expect(step<120,"Reserve duty did not return the turn to the player");
            if (game.turn.prompt!=TurnPrompt::none) acknowledge(game,defs);
            else runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            const bool handover=resume_handover && !game.position.tiles[city].unit;
            if (step==0 || handover) {
                auto bytes=persistence::encode_game_save(game,1,defs);
                game=persistence::decode_game_save(bytes,game.content_id,defs).state;
                if (handover) {
                    expect(game.position.countries.at(1).front.reserve_unit==reserve,
                           "Cold restore lost the reserve assigned to the vacant city");
                    resume_handover=false;
                }
            }
        }
        expect(!resume_handover,"The wounded garrison never evacuated before the replacement moved");
        return game;
    };
    const auto quiet=play_enemy(initial), defended=play_enemy(threatened);
    expect(!quiet.position.tiles[city].unit || quiet.position.tiles[city].unit->identity!=reserve,
           "An unthreatened rear city drew the field reserve");
    const auto& guard=defended.position.tiles[city].unit;
    expect(guard && guard->identity==reserve,"The player's approach did not bring the rear reserve into the city");
    const auto& front=defended.position.tiles[objective];
    expect(front.country==1 || (front.unit && front.unit->strength<defenders),
           "Sending the reserve cancelled the army's main operation");

    auto siege=initial;
    station_unit(siege.position,defs,1,city,0);
    auto& holder=*siege.position.tiles[city].unit;
    holder.behavior=3;
    holder.strength=1;
    const auto veteran=holder.identity;
    move(siege,defs,raider,city-1);
    auto rotation=play_enemy(siege,true);
    const auto& replacement=rotation.position.tiles[city].unit;
    expect(replacement && replacement->identity==reserve,
           "The named reserve must replace the badly wounded garrison of the secondary city");
    expect(std::any_of(rotation.position.tiles.begin(),rotation.position.tiles.end(),[&](const auto& tile) {
        return tile.country==1 && tile.unit && tile.unit->identity==veteran;
    }),"The evacuated garrison must survive the handover");
    const auto& offensive=rotation.position.tiles[objective];
    expect(offensive.country==1 || (offensive.unit && offensive.unit->strength<defenders),
           "Relieving the rear city abandoned the main offensive");

    siege.position.tiles[city].unit->strength=siege.position.tiles[city].unit->maximum_strength;
    const auto healthy=play_enemy(siege);
    expect(healthy.position.tiles[city].unit && healthy.position.tiles[city].unit->identity==veteran,
           "An intact rear garrison must keep its city");
}

void test_national_investment(const CombatDefinitions& defs) {
    constexpr int width=17, capital=3*width+6, port=capital+width+3, arsenal=capital+2;
    for (bool maritime : {false,true}) {
        auto game=two_country_field(width,7,{capital});
        auto& board=game.position;
        auto& nation=board.countries.at(1);
        nation.name=nation.army_country_name=maritime ? "gbr" : "aus";
        for (int tile=0;tile<board.grid.tile_count();++tile) {
            board.tiles[tile].active=true;
            board.tiles[tile].terrain_id=0;
            board.tiles[tile].movement_cost=1;
            change_territory_owner(board,tile,tile%width>=6 ? 1 : 0);
        }
        board.tiles[capital].construction=ConstructionSnapshot{0,3,1};
        board.tiles[port].terrain_id=1;
        board.tiles[port].construction=ConstructionSnapshot{3,2};
        board.tiles[arsenal].construction=ConstructionSnapshot{1,2};
        station_unit(board,defs,0,capital-2,0);
        station_unit(board,defs,1,capital,0);
        station_unit(board,defs,1,port,15);
        nation.army_technology.fill(-1);
        nation.resources={300,160,1000};
        begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
        acknowledge(game,defs);
        move(game,defs,capital-2,capital-1);
        advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
        acknowledge(game,defs);
        const auto track=maritime ? ReformTrack::navy_transport : ReformTrack::ordnance_fort;
        bool invested=false;
        for (int step=0;step<40 && game.turn.current_country==1;++step) {
            const auto before=board.countries.at(1).resources;
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action || tick.action->command.kind!=AiCommandKind::reform) continue;
            const auto& paid=board.countries.at(1);
            const auto cost=reform_cost(1);
            expect(paid.reform_level(track)==1 && paid.resources.money==before.money-cost.money &&
                   paid.resources.industry==before.industry-cost.industry,"Same-budget countries chose the wrong investment or price");
            invested=true;
            break;
        }
        expect(invested,"National policy failed to fund a real reform under pressure");
    }
}

void test_simultaneous_operations(const CombatDefinitions& defs) {
    constexpr int width=39, west=3*width+5, east=3*width+33;
    auto game=two_country_field(width,7,{west,east});
    auto& board=game.position;
    for (auto& site : board.tiles) { site.active=true; site.movement_cost=1; }
    for (int id=0;id<board.grid.tile_count();++id) {
        board.tiles[id].terrain_id=0;
        change_territory_owner(board,id,1);
    }
    for (auto& [seat,nation] : board.countries) nation.resources={0,0,1000};
    for (int city : {west,east}) {
        board.tiles[city].construction=ConstructionSnapshot{0,3};
        station_unit(board,defs,0,city,1);
        station_unit(board,defs,1,city+3,10);
        station_unit(board,defs,1,city+4,6);
    }
    board.tiles[west].objective=1;
    station_unit(board,defs,1,west+2,1);
    const int west_hp=board.tiles[west].unit->strength,east_hp=board.tiles[east].unit->strength;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    acknowledge(game,defs);
    std::set<std::uint64_t> acted;
    std::optional<TheaterOperation> saved_op;
    for (int step=0;game.battle.round<=3 && !game.battle.player_won;++step) {
        expect(step<400,"Two theaters did not settle");
        if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
        if (game.turn.current_country==0) {
            advance_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
            continue;
        }
        const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
        const auto& orders=board.countries.at(1).front;
        if (!saved_op && orders.target==west && !orders.operations.empty()) {
            saved_op=orders.operations.front();
            expect(saved_op->target==east && saved_op->sector==1 && saved_op->line!=saved_op->wing,
                   "Separate armies did not receive the second objective");
            const auto bytes=persistence::encode_game_save(game,1,defs);
            game=persistence::decode_game_save(bytes,game.content_id,defs).state;
            expect(board.countries.at(1).front.operations.front()==*saved_op,"Reload reassigned the two formations");
        }
        if (!tick.action) continue;
        const auto& cmd=tick.action->command;
        const bool move=cmd.kind==AiCommandKind::move;
        if (!move && cmd.kind!=AiCommandKind::attack && cmd.kind!=AiCommandKind::steady_attack) continue;
        const auto& actor=board.tiles[move?cmd.target:cmd.source].unit;
        if (actor && board.grid.distance(cmd.target,east)<=3) acted.insert(actor->identity);
    }
    expect(saved_op && acted.contains(saved_op->line) && acted.contains(saved_op->wing),
           "Both formations must act in the second theater");
    const auto hurt=[&](int city,int hp) {
        return board.tiles[city].country==1 || !board.tiles[city].unit || board.tiles[city].unit->strength<hp;
    };
    expect(hurt(west,west_hp) && hurt(east,east_hp),"One theater broke off before engaging its defender");
}

void test_besieged_garrison_rotation(const CombatDefinitions& defs) {
    constexpr int width=15, rows=7, city=3*width+6, cavalry=city+3;
    auto opening=two_country_field(width,rows,{city});
    auto& board=opening.position;
    for (int tile=0;tile<board.grid.tile_count();++tile) {
        auto& site=board.tiles[tile];
        site.active=true;
        site.terrain_id=0;
        site.movement_cost=1;
        change_territory_owner(board,tile,tile%width<6 ? 0 : 1);
    }
    board.tiles[city].construction=ConstructionSnapshot{0,2};
    board.tiles[city].objective=1;
    for (auto& [id,nation]:board.countries) {
        nation.resources={0,0,300};
        nation.army_technology.fill(-1);
    }
    station_unit(board,defs,0,city-1,0);
    station_unit(board,defs,1,city,0);
    station_unit(board,defs,1,cavalry,6);
    board.tiles[city].unit->behavior=3;
    const auto replacement=board.tiles[cavalry].unit->identity;
    const auto wounded=board.tiles[city].unit->identity;
    opening.turn.current_country=1;
    begin_battle_turn(board,defs,opening.battle,opening.turn,opening.battle_random);
    acknowledge(opening,defs);
    board.tiles[city].unit->strength=board.tiles[city].unit->maximum_strength/4;

    enum class Relief { available, across_water, scripted_hold };
    for (auto relief : {Relief::available,Relief::across_water,Relief::scripted_hold}) {
        auto game=opening;
        if (relief==Relief::across_water)
            for (int row=0;row<rows;++row) game.position.tiles[row*width+8].terrain_id=1;
        if (relief==Relief::scripted_hold) game.position.tiles[city].unit->behavior_round=game.battle.round+2;
        bool withdrew=false;
        for (int step=0;game.turn.current_country==1 && !game.battle.player_won;++step) {
            expect(step<100,"City relief did not return the turn to the player");
            if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
            const auto tick=runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (tick.action && tick.action->command.kind==AiCommandKind::move && tick.action->command.source==city) {
                expect(relief==Relief::available,"The wounded holder left without a route or before its scripted release");
                const auto& shelter=game.position.tiles[tick.action->command.target];
                expect(!game.position.tiles[city].unit && shelter.unit && shelter.unit->identity==wounded,
                       "Relief displaced the garrison without a settled withdrawal");
                withdrew=true;
                auto bytes=persistence::encode_game_save(game,1,defs);
                game=persistence::decode_game_save(bytes,game.content_id,defs).state;
            }
        }
        const auto& guard=game.position.tiles[city].unit;
        if (relief==Relief::available)
            expect(withdrew && guard && guard->identity==replacement,
                   "The approaching cavalry did not relieve the wounded city garrison after reload");
        else expect(guard && guard->identity==wounded,"The city lost its assigned garrison during its own turn");
    }
}

void test_mobilized_city_defense(const CombatDefinitions& defs) {
    constexpr int width = 13, city = 3*width+6;
    auto opening = two_country_field(width,7,{city});
    auto& board = opening.position;
    for (int tile=0; tile<board.grid.tile_count(); ++tile) {
        board.tiles[tile].active = true;
        board.tiles[tile].movement_cost = 1;
        change_territory_owner(board,tile,tile%width<6 ? 0 : 1);
    }
    board.tiles[city].construction = ConstructionSnapshot{0,4};
    board.tiles[city].objective = 1;
    station_unit(board,defs,0,city-1,1);
    station_unit(board,defs,0,city-width,6);
    station_unit(board,defs,1,city,0);
    board.tiles[city].unit->behavior = 3;
    opening.turn.current_country = 1;
    begin_battle_turn(board,defs,opening.battle,opening.turn,opening.battle_random);
    acknowledge(opening,defs);
    board.tiles[city].unit->strength = 20;
    const auto original = board.tiles[city].unit->identity;

    for (bool funded : {false,true}) {
        auto game = opening;
        game.position.countries.at(1).resources = {funded ? 200 : 0,65,300};
        int shelter = -1;
        bool recruited = false;
        for (int step=0; game.turn.current_country==1 && !game.battle.player_won; ++step) {
            expect(step<100,"The defense did not return control to the attacking player");
            if (game.turn.prompt!=TurnPrompt::none) { acknowledge(game,defs); continue; }
            const auto funds = game.position.countries.at(1).resources;
            const auto tick = runtime::advance_computer_play(game,defs,AiPolicy::enhanced);
            if (!tick.action) continue;
            const auto& action = tick.action->command;
            if (action.kind==AiCommandKind::move && action.source==city) {
                expect(funded && shelter<0,"City holder withdrew without funding or withdrew twice");
                shelter = action.target;
                expect(game.position.tiles[shelter].unit->identity==original && !game.position.tiles[city].unit,
                       "The old garrison did not reach shelter before recruitment");
                const auto bytes = persistence::encode_game_save(game,2,defs);
                game = persistence::decode_game_save(bytes,game.content_id,defs).state;
            }
            if (action.kind==AiCommandKind::card && action.target==city && game.position.tiles[city].unit) {
                expect(shelter>=0 && !recruited,"Muster did not follow a single settled withdrawal");
                const auto cost = card_cost(defs,action.card,&game.position.tiles[city]);
                const auto& balance = game.position.countries.at(1).resources;
                expect(funds.money-balance.money==cost.money && funds.industry-balance.industry==cost.industry &&
                       game.position.tiles[city].unit->identity!=original,"Muster charged incorrectly after restore");
                recruited = true;
            }
        }
        expect(funded==recruited,"The funded and unfunded defenses made the same purchase");
        acknowledge(game,defs);
        for (int attacker : {city-1,city-width}) {
            if (game.position.tiles[city].unit && attack_range_allows(game.position,defs,attacker,attacker,city))
                fire(game,defs,attacker,city);
        }
        std::cout << (funded ? "Mobilized" : "Unfunded") << " city after the player's volley: "
                  << (game.position.tiles[city].unit ? game.position.tiles[city].unit->strength : 0)
                  << " strength, withdrawal tile " << shelter << '\n';
        expect(game.position.tiles[city].unit.has_value()==funded,
               "The payable relief must change whether a defender survives the player's attack");
    }
}

void test_qing_investment(runtime::GameState opening, const CombatDefinitions& defs) {
    constexpr int qing = 11, guangzhou = 19410;
    acknowledge(opening,defs);
    const auto saved=persistence::encode_game_save(opening,1,defs);
    auto navy=persistence::decode_game_save(saved,opening.content_id,defs).state;
    auto army=persistence::decode_game_save(saved,opening.content_id,defs).state;
    expect(develop_country(navy.position,qing,guangzhou,ReformTrack::navy_transport) &&
           develop_country(army.position,qing,guangzhou,ReformTrack::army_org),"Qing city could not invest in both routes");
    const auto funds=navy.position.countries.at(qing).resources;
    expect(funds==ResourceAmounts{120,50,490} && funds==army.position.countries.at(qing).resources,
           "A national investment must compete for the same opening budget");
    expect(!develop_country(navy.position,qing,guangzhou,ReformTrack::navy_transport) &&
           navy.position.countries.at(qing).resources==funds,"Unaffordable second reform charged the treasury");
    int site=-1;
    for (int id:navy.position.countries.at(qing).territory_order)
        if (can_play_card(navy.position,defs,qing,0,id)) { site=id; break; }
    expect(site>=0,"Qing needs a working recruitment city after investing");
    // Resume both alternatives before using the standard infantry recruitment card.
    auto recruit=[&](runtime::GameState& game) {
        auto data=persistence::encode_game_save(game,2,defs);
        auto next=persistence::decode_game_save(data,game.content_id,defs).state;
        expect(execute_card_purchase(next.position,defs,qing,0,site).recruited,"Qing deployment failed after recovery");
        return *next.position.tiles[site].unit;
    };
    auto seaborne=recruit(navy), trained=recruit(army);
    expect(seaborne.transported && !trained.transported && trained.veteran_level==seaborne.veteran_level+1,
           "Choosing naval transport or army organization must change the deployed Qing unit");
}

void test_specialist_equipment(const CombatDefinitions& defs) {
    constexpr int width=13, road=2*width, city=road+1, gun=road+7, enemy=gun+2;
    constexpr auto bridge=OrdnanceId::pontoon_wagon, rockets=OrdnanceId::congreve_rocket;
    auto game=two_country_field(width,5,{city,enemy});
    auto& board=game.position;
    for (int id=road;id<road+width;++id) {
        board.tiles[id].active=true;
        board.tiles[id].movement_cost=1;
        change_territory_owner(board,id,id<enemy ? 0 : 1);
    }
    board.tiles[city].construction=ConstructionSnapshot{0,3};
    board.tiles[enemy].construction=ConstructionSnapshot{0,3};
    station_unit(board,defs,0,city,0);
    station_unit(board,defs,0,city+1,6);
    station_unit(board,defs,0,gun,10);
    station_unit(board,defs,1,enemy,0);
    station_unit(board,defs,1,enemy+1,0);
    board.tiles[city+1].river_edges=1;
    board.tiles[city+2].river_edges=1<<3;
    begin_battle_turn(board,defs,game.battle,game.turn,game.battle_random);
    acknowledge(game,defs);
    const auto funds=board.countries.at(0).resources;
    expect(!order_manufacture(board,0,city,rockets,game.battle.round) &&
           board.countries.at(0).resources==funds,"Rocket manufacture charged before the reform");
    expect(order_manufacture(board,0,city,bridge,game.battle.round),"Could not order bridging equipment");
    next_player_turn(game,defs,0);
    auto unassisted=game;
    expect(dispatch_equipment(board,defs,0,city,bridge),"Could not equip the engineer detachment at its depot");
    auto refused=execute_movement(unassisted.position,defs,0,city+1,city+3,unassisted.battle,
        unassisted.battle_random,unassisted.platform_random,false,&unassisted.headquarters);
    expect(refused.status==MovementStatus::unreachable,"The unaided formation marched through an unbridged river");
    move(game,defs,city+1,city+3);
    expect(develop_country(board,0,city,ReformTrack::ordnance_fort) &&
           !order_manufacture(board,0,city,rockets,game.battle.round),"Rocket order bypassed the second reform");
    board.tiles[road].construction=ConstructionSnapshot{1,2};
    board.tiles[gun].construction=ConstructionSnapshot{0,2};
    auto inland=board;
    const auto treasury=board.countries.at(0).resources;
    expect(develop_country(inland,0,gun,ReformTrack::ordnance_fort) &&
           develop_country(board,0,city,ReformTrack::ordnance_fort),"Both cities must be able to fund the reform");
    const auto& direct=inland.countries.at(0).resources;
    const auto& local=board.countries.at(0).resources;
    expect(direct.money==treasury.money-150 && direct.industry==treasury.industry-50 &&
           local.money==treasury.money-120 && local.industry==treasury.industry-60,
           "A neighbouring arsenal must substitute real local industry for gold");
    expect(
           order_manufacture(board,0,city,rockets,game.battle.round),"Rocket workshop failed at the reform boundary");
    next_player_turn(game,defs,0);
    next_player_turn(game,defs,0);
    expect(dispatch_equipment(board,defs,0,gun,rockets),"Rockets did not leave stock for the field battery");
    const auto save=persistence::encode_game_save(game,1,defs);
    game=persistence::decode_game_save(save,game.content_id,defs).state;
    for (int turn=0;turn<3 && !board.consignments.empty();++turn) next_player_turn(game,defs,0);
    expect(board.tiles[gun].unit->equipment==rockets,"The shipment did not reach the battery after reload");
    auto ordinary=game;
    ordinary.position.tiles[gun].unit->equipment=OrdnanceId::none;
    fire(ordinary,defs,gun,enemy);
    fire(game,defs,gun,enemy);
    for (int tile : {enemy,enemy+1})
        expect(board.tiles[tile].unit && ordinary.position.tiles[tile].unit &&
               board.tiles[tile].unit->morale==ordinary.position.tiles[tile].unit->morale-1,
               "A rocket impact failed to shake a surviving hostile formation");
}

void test_field_supply(runtime::GameState game,const CombatDefinitions& defs) {
    acknowledge(game,defs);
    constexpr int paris=6572, battery=6797, target=6799;
    constexpr auto carriage=OrdnanceId::gribeauval_carriage;
    auto& board=game.position;
    auto trade=board;
    const auto before_trade=trade.countries.at(0).resources;
    expect(execute_trade(trade,0,paris,2,2),"The French capital must allow the player to buy provisions");
    expect(trade.countries.at(0).resources.food==before_trade.food+50 &&
           trade.countries.at(0).resources.money<before_trade.money,"Food imports must be paid from the treasury");
    const auto funds=board.countries.at(0).resources;
    expect(order_manufacture(board,0,paris,carriage,game.battle.round),"Paris could not accept a real production order");
    expect(!order_manufacture(board,0,paris,carriage,game.battle.round),"Paris charged twice for the same workshop");
    expect(board.countries.at(0).resources.money==funds.money-22 && board.countries.at(0).resources.industry==funds.industry-14,
           "Manufacture must debit national money and industry exactly once");
    expect(!dispatch_equipment(board,defs,0,battery,carriage),"Unfinished equipment reached the field");
    next_player_turn(game,defs,0);
    expect(dispatch_equipment(board,defs,0,battery,carriage) && board.depots.at(paris).stock[1]==0 &&
           board.consignments.size()==1 && !dispatch_equipment(board,defs,0,battery,carriage),
           "Completed stock must enter exactly one shipment");
    auto intercepted=game;
    change_territory_owner(intercepted.position,paris,2);
    expect(intercepted.position.consignments.empty() && intercepted.position.depots.at(paris).stock[1]==1 &&
           !dispatch_equipment(intercepted.position,defs,0,battery,carriage),
           "Taking the depot must transfer the consignment there and cut the former owner's supply");
    const auto saved=persistence::encode_game_save(game,1,defs);
    auto resumed=persistence::decode_game_save(saved,game.content_id,defs).state;
    for (int turn=0;turn<12 && !game.position.consignments.empty();++turn) {
        next_player_turn(game,defs,0);
        next_player_turn(resumed,defs,0);
    }
    expect(resumed==game && board.consignments.empty() && board.tiles[battery].unit->equipment==carriage,
           "The same unit must receive the same equipment after reload");
    auto ordinary=game;
    ordinary.position.tiles[battery].unit->equipment=OrdnanceId::none;
    fire(ordinary,defs,battery,target);
    fire(game,defs,battery,target);
    auto survivors=[&](const runtime::GameState& g) {
        const auto& unit=g.position.tiles[target].unit;
        return unit ? unit->strength : 0;
    };
    expect(survivors(game)<survivors(ordinary),"The issued equipment must change an actual engagement");
}

void test_rhine(runtime::GameState game, const CombatDefinitions& defs) {
    acknowledge(game,defs);
    auto& battery = *game.position.tiles[6797].unit;
    expect(battery.commander->definition_id == 20105 && battery.behavior == 3 && battery.behavior_round == 4,
           "Napoleon must enter with his original 1806 battery and reserve orders");
    const auto first = game.position.tiles[6799].unit->strength;
    fire(game,defs,6797,6799);
    const auto after_guns = game.position.tiles[6799].unit->strength;
    expect(after_guns < first,"Artillery must weaken the garrison");
    // Move the light infantry into firing position and engage the same garrison.
    bool supported = false;
    const auto formation_tiles = game.position.countries.at(0).territory_order;
    for (int id : formation_tiles) {
        const auto& tile = game.position.tiles[id];
        if (!tile.unit || defs.armies.at(tile.unit->definition_index).category != ArmyCategory::infantry)
            continue;
        const auto routes = query_movement(game.position,defs,id,{0});
        for (int dest : routes.destinations) {
            if (!attack_range_allows(game.position,defs,id,dest,6799)) continue;
            move(game,defs,id,dest);
            fire(game,defs,dest,6799);
            supported = true;
            break;
        }
        if (supported) break;
    }
    expect(supported, "Infantry must be able to follow the battery against Ulm");
    const auto& defender = game.position.tiles[6799].unit;
    expect(!defender || defender->strength < after_guns,"Second attack must settle against the weakened defender");
    for (int round = 2; round <= 4; ++round) next_player_turn(game,defs,0);
    expect(game.position.tiles[6797].unit->behavior == 0, "Napoleonic reserve must release on round four");
}

void test_lake_transport(runtime::GameState game, const CombatDefinitions& defs) {
    acknowledge(game,defs);
    constexpr int shore = 7229, lake = 7230, transport = 46;
    const int player = game.turn.current_country;
    auto& board = game.position;
    expect(can_play_card(board,defs,player,transport,shore) &&
           execute_card_purchase(board,defs,player,transport,shore).purchased &&
           board.tiles.at(shore).unit->transported, "The Swiss battery must first acquire transport");
    const auto before = persistence::encode_game_save(game,1,defs);
    const auto blocked = execute_movement(board,defs,player,shore,lake,game.battle,
                                          game.battle_random,game.platform_random,false,&game.headquarters);
    expect(blocked.status == MovementStatus::unreachable && persistence::encode_game_save(game,1,defs) == before,
           "A transport purchase must not open Lake Constance or spend a move on rejection");
    const auto march = query_movement(board,defs,shore,{player});
    const auto land = std::find_if(march.destinations.begin(),march.destinations.end(),[&](int dest) {
        return board.tiles.at(dest).terrain_id != 1;
    });
    expect(land != march.destinations.end(),"The battery must retain a legal land route");
    move(game,defs,shore,*land);
}

void test_overseas(runtime::GameState game, const CombatDefinitions& defs) {
    acknowledge(game,defs);
    const auto& madras = game.position.tiles[22836];
    expect(madras.unit && madras.unit->commander->definition_id == 302 && madras.construction,
           "Wellesley's original guard must govern Madras");
    auto empty = madras;
    empty.unit.reset();
    expect(tile_income(madras,defs).money > tile_income(empty,defs).money, "Original economic skill must raise revenue");
    auto& board = game.position;
    const int transport = 20115, landfall = 19466, approach = 19465, havana = 19248;
    const auto unit_id = board.tiles[transport].unit->identity;
    expect(board.tiles[transport].terrain_id == 1 && board.tiles[transport].unit->transported,
           "Caribbean infantry must be embarked on entry");
    auto sail = [&](int source,int destination) {
        std::vector<int> distance(board.tiles.size(),-1);
        std::queue<int> frontier;
        distance.at(destination)=0;frontier.push(destination);
        while(!frontier.empty()){
            int current=frontier.front();frontier.pop();
            for(int n:board.grid.neighbors(current)){
                if(n<0 || distance[n]>=0 || board.tiles[n].terrain_id!=1)continue;
                if(n!=source && board.tiles[n].unit)continue;
                distance[n]=distance[current]+1;frontier.push(n);
            }
        }
        int voyages=0;
        while(source!=destination && voyages<30){
            if(board.tiles.at(source).unit->movement<=0)next_player_turn(game,defs,1);
            int closest=source;
            for(int n:query_movement(board,defs,source,{1}).destinations){
                if(distance[n]>=0 && distance[n]<distance[closest])closest=n;
            }
            expect(closest!=source,"The Caribbean route must give the convoy a legal approach");
            move(game,defs,source,closest);source=closest;++voyages;
        }
        expect(source==destination,"The convoy did not arrive");
        return voyages;
    };
    const int legs=sail(transport,landfall);
    std::cout<<"Convoy arrived after "<<legs<<" moves with "<<board.countries.at(1).resources.food<<" food"<<std::endl;
    expect(legs>=2,"Jamaica and Cuba must allow multiple turns at sea");
    expect(board.tiles[landfall].terrain_id != 1 && board.tiles[landfall].unit->identity == unit_id &&
           board.tiles[landfall].unit->movement == 0, "Landing must preserve the army and spend its movement");
    next_player_turn(game,defs,1);
    move(game,defs,landfall,approach);
    const int escort=19034;
    const int station=19032;
    expect(attack_range_allows(board,defs,escort,station,havana),"Anchorage must cover the objective");
    sail(escort,station);
    std::cout<<"Escort on station with "<<board.countries.at(1).resources.food<<" food"<<std::endl;
    for (int i=0; i<8 && board.tiles[havana].unit; ++i) {
        fire(game,defs,station,havana);
        if (board.tiles[havana].unit) fire(game,defs,approach,havana);
        next_player_turn(game,defs,1);
    }
    expect(!board.tiles[havana].unit,"Naval and infantry fire should clear the defended objective");
    const auto old_income = country_income(board,defs,1);
    move(game,defs,approach,havana);
    expect(board.tiles[havana].country == 1 && board.tiles[havana].unit->identity == unit_id &&
           country_income(board,defs,1).money > old_income.money, "Taking Havana must transfer the city and its income");
    const auto save = persistence::encode_game_save(game,2,defs);
    const auto reload = persistence::decode_game_save(save,game.content_id,defs);
    expect(reload.state.position == board && reload.state.battle == game.battle, "Captured city and landed infantry must survive reload");
}

// Exercise the same purchase, ownership and settlement rules as a player. Other
// countries hold position so the effect of one economic decision is measurable.
struct FiscalOpening {
    int cities;
    ResourceAmounts reserves;
    int city_tile;
    int treasury_if_held;
    int treasury_if_lost;
};

std::map<std::string, FiscalOpening> fiscal_openings() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path() / "fixtures/1805-openings.tsv");
    expect(file.good(), "Missing historical opening expectations");
    std::map<std::string, FiscalOpening> rows;
    std::string line;
    std::getline(file, line);
    while (std::getline(file, line)) {
        std::istringstream input(line);
        std::string country;
        FiscalOpening row{};
        expect(bool(input >> country >> row.cities >> row.reserves.money >> row.reserves.industry >>
                    row.reserves.food >> row.city_tile >> row.treasury_if_held >> row.treasury_if_lost),
               "Invalid historical opening expectation");
        expect(rows.emplace(country, row).second, "Duplicate country in opening expectations");
    }
    expect(rows.size() == 32, "Expected a fiscal case for every selectable country");
    return rows;
}

void test_opening_economy(const runtime::GameState& game, const CombatDefinitions& definitions, int player,
                          const FiscalOpening& expected) {
    const auto& position = game.position;
    const auto income = country_income(position, definitions, player);
    const auto upkeep = country_food_consumption(position, definitions, player);
    const auto& country = position.countries.at(player);
    const auto& stock = country.resources;
    std::array<int,5> sites{};
    for (int id : country.territory_order) {
        const auto& building = position.tiles.at(id).construction;
        if (building) ++sites.at(building->type);
    }
    std::cout << "ECON " << country.name << " " << stock.money << " " << stock.industry << " " << stock.food
              << " " << income.money << " " << income.industry << " " << income.food << " " << upkeep;
    for (auto count : sites) std::cout << " " << count;
    std::cout << std::endl;
    expect(stock == expected.reserves && sites[0] == expected.cities,
           "Opening treasury or number of taxable cities differs on the live board");
    expect(income.money > 0 && income.industry > 0 && income.food >= upkeep,
           "Opening districts must support the field army and replenish both currencies");
    const auto opposing = std::find_if(position.countries.begin(), position.countries.end(),
        [&](const auto& other) { return other.second.relationship_group != country.relationship_group; });
    expect(opposing != position.countries.end(), "Missing opposing coalition");
    const int opponent = opposing->first;
    int grain_tile = -1;
    std::set<int> choices;
    for (int tile : country.territory_order) {
        const auto& site = position.tiles.at(tile);
        if (site.unit || !site.construction) continue;
        if (site.construction->type == 4 && (grain_tile < 0 ||
            site.construction->level > position.tiles.at(grain_tile).construction->level)) grain_tile = tile;
        for (const auto& [card, offer] : definitions.cards) {
            if (offer.kind == CardKind::recruit && can_play_card(position, definitions, player, card, tile))
                choices.insert(offer.army_type);
        }
    }
    expect(choices.size() >= 2, "Need at least two affordable troop types on unoccupied sites");
    auto remount = game;
    int stable = -1;
    for (int tile : country.territory_order) {
        const auto& site = position.tiles.at(tile);
        if (site.construction && site.construction->type == 2 && !site.unit) {
            stable = tile;
            break;
        }
    }
    if (stable < 0) {
        // A country without a standing establishment can fund a remount
        // service. The reform and the first mounted formation are separate purchases.
        stable = expected.city_tile;
        expect(!can_place_card(remount.position,definitions,player,17,stable),
               "An ordinary city must not offer cavalry before army reform");
        const auto before = remount.position.countries.at(player).resources;
        expect(develop_country(remount.position,player,stable,ReformTrack::army_org),
               "A country without a stud must be able to fund an army reform");
        const auto& after = remount.position.countries.at(player).resources;
        expect(after.money == before.money-75 && after.industry == before.industry-25 &&
               can_place_card(remount.position,definitions,player,17,stable) &&
               !can_place_card(remount.position,definitions,player,18,stable),
               "Paid local remounts must unlock basic light cavalry only");
    }
    bool mounted = false;
    for (int turn = 0; turn < 4 && !mounted; ++turn) {
        for (const auto& [card, offer] : definitions.cards) {
            if (offer.army_type != 6 || !can_play_card(remount.position,definitions,player,card,stable)) continue;
            const auto before = remount.position.countries.at(player).resources;
            const auto order = execute_card_purchase(remount.position,definitions,player,card,stable);
            const auto& unit = remount.position.tiles.at(stable).unit;
            const auto& after = remount.position.countries.at(player).resources;
            expect(order.recruited && unit && definitions.armies.at(unit->definition_index).category == ArmyCategory::cavalry &&
                   after.money == before.money - order.cost.money && after.industry == before.industry - order.cost.industry,
                   "Recruiting light cavalry must put a mounted unit on the board and debit the national treasury");
            mounted = true;
            break;
        }
        if (!mounted) next_player_turn(remount,definitions,player);
    }
    expect(mounted, "Opening income must support a paid cavalry order within four national turns");
    expect(grain_tile >= 0, "Need an exposed productive grain district");
    auto retained_farm = game;
    auto lost_farm = game;
    change_territory_owner(lost_farm.position, grain_tile, opponent);
    // By the third round both countries have collected at least one harvest.
    for (int turn = 0; turn < 2; ++turn) {
        next_player_turn(retained_farm, definitions, player);
        next_player_turn(lost_farm, definitions, player);
    }
    expect(lost_farm.position.countries.at(player).resources.food < retained_farm.position.countries.at(player).resources.food &&
           lost_farm.position.countries.at(opponent).resources.food > retained_farm.position.countries.at(opponent).resources.food,
           "Transferring the farm must reduce the former owner's stores and feed the new owner");
    std::cout << "CHOICES " << country.name << " " << choices.size() << std::endl;

    // Let both economies settle through the normal country scheduler. The
    // only intervention is the transfer of one unoccupied taxable city.
    const int exposed_city = expected.city_tile;
    const auto& city = position.tiles.at(exposed_city);
    expect(city.country == player && city.construction && city.construction->type == 0 && !city.unit,
           "The documented fiscal city must be owned, taxable and ungarrisoned at start");
    auto held = game;
    auto ceded = game;
    change_territory_owner(ceded.position, exposed_city, opponent);
    const int revenue_lost = income.money - country_income(ceded.position, definitions, player).money;
    for (int turn = 0; turn < 4; ++turn) {
        next_player_turn(held, definitions, player);
        next_player_turn(ceded, definitions, player);
    }
    const int held_money = held.position.countries.at(player).resources.money;
    const int ceded_money = ceded.position.countries.at(player).resources.money;
    if (held_money != expected.treasury_if_held || ceded_money != expected.treasury_if_lost) {
        throw std::runtime_error("Four-turn treasury (held/lost) expected " +
            std::to_string(expected.treasury_if_held) + "/" + std::to_string(expected.treasury_if_lost) +
            ", received " + std::to_string(held_money) + "/" + std::to_string(ceded_money));
    }
    std::cout << "CITYLOSS " << country.name << " " << exposed_city << " " << revenue_lost
              << " " << held_money << " " << ceded_money << std::endl;

    const auto recruit_at_site = [&](runtime::GameState& trial, int card) {
        for (int tile : trial.position.countries.at(player).territory_order) {
            if (can_play_card(trial.position, definitions, player, card, tile))
                return execute_card_purchase(trial.position, definitions, player, card, tile).recruited;
        }
        return false;
    };
    auto trial = game;
    if (country.name == "gbr") {
        expect(recruit_at_site(trial, 34), "British naval budget must fund an opening frigate");
    } else if (country.name == "hai") {
        expect(!recruit_at_site(trial, 33), "Haiti must initially choose between infantry and saving for a ship");
        next_player_turn(trial, definitions, player);
        expect(recruit_at_site(trial, 33), "Saving one turn must let Haiti build a light warship");
        auto infantry_first = game;
        expect(recruit_at_site(infantry_first, 0), "Haiti needs a viable first-turn infantry alternative");
        next_player_turn(infantry_first, definitions, player);
        expect(!recruit_at_site(infantry_first, 33), "Raising infantry must delay the ship purchase");
        next_player_turn(infantry_first, definitions, player);
        expect(recruit_at_site(infantry_first, 33), "Infantry first must allow ship construction on turn three");
    } else if (country.name == "swe") {
        expect(recruit_at_site(trial, 25), "Swedish ironworking district must support an opening gun battery");
    } else if (country.name == "sik" || country.name == "mhr") {
        expect(recruit_at_site(trial, 17), "The cavalry start must be able to purchase a mounted unit");
    }
}

void test_opening(runtime::GameState game, const CombatDefinitions& definitions, int player) {
    auto& position = game.position;
    expect(game.turn.current_country == player && !position.countries.at(player).ai_controlled, "Wrong starting country");
    expect(!refresh_battle_result(position, game.battle), "Conquest finished on entry");
    test_objectives(game, player, true);
    test_objectives(game, player, false);
    int flags = 0;
    for (const auto& tile : position.tiles)
        if (battle_objective_markers(tile).area) ++flags;
    expect(flags == 4, "Each operation has two friendly and two enemy flags");
    bool movement = false, contact = false, recruited = false;
    for (int id : position.countries.at(player).territory_order) {
        const auto& tile = position.tiles.at(id);
        if (tile.unit) {
            const auto moves = query_movement(position, definitions, id, {player});
            movement |= !moves.destinations.empty();
            for (const auto& [other, country] : position.countries) {
                if (country.relationship_group == position.countries.at(player).relationship_group) continue;
                for (int target : country.territory_order) {
                    if (position.tiles.at(target).unit && position.grid.distance(id, target) <= 4) contact = true;
                }
            }
        } else if (tile.construction && !recruited) {
            for (const auto& [card, def] : definitions.cards) {
                if (def.army_type < 0 || !can_play_card(position, definitions, player, card, id)) continue;
                auto trial = position;
                const auto result = execute_card_purchase(trial, definitions, player, card, id);
                recruited = result.recruited && trial.tiles.at(id).unit.has_value();
                if (recruited) break;
            }
        }
    }
    expect(movement && contact, "Country needs a mobile force and an opposing formation within four hexes");
    expect(country_income(position,definitions,player).food>=55,
           "A campaign-scale starting country must have productive rural districts");
    expect(recruited, "Country needs an affordable opening recruitment site");
    auto bytes = persistence::encode_game_save(game, 1, definitions);
    auto loaded = persistence::decode_game_save(bytes, game.content_id, definitions);
    expect(loaded.state.position == position && loaded.state.turn == game.turn, "World position changed on reload");
}
}

int main(int argc, char** argv) {
    try {
        const bool field_only=argc==3 && std::string_view(argv[2])=="--field-orders";
        expect(argc == 2 || field_only, "Pass the world assets directory and optionally --field-orders");
        const std::filesystem::path assets = argv[1];
        std::ifstream stream(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(stream);
        test_field_march_through_a_pass(catalog.definitions);
        test_isolated_coast(catalog.definitions);
        test_overseas_expedition(catalog.definitions,15);
        test_overseas_expedition(catalog.definitions,17);
        test_fleet_reacts_to_a_coastal_raid(catalog.definitions,false);
        test_fleet_reacts_to_a_coastal_raid(catalog.definitions,true);
        test_moving_fleet_objective(catalog.definitions);
        test_crowded_fleet_approach(catalog.definitions);
        test_interrupted_convoy(catalog.definitions);
        test_army_cut_off_from_grain(catalog.definitions);
        test_reserve_response(catalog.definitions);
        test_simultaneous_operations(catalog.definitions);
        test_national_investment(catalog.definitions);
        test_specialist_equipment(catalog.definitions);
        test_besieged_garrison_rotation(catalog.definitions);
        test_mobilized_city_defense(catalog.definitions);
        test_rebuild_after_losing_field_army(catalog.definitions);
        test_rebuild_from_last_port(catalog.definitions);
        if (field_only) return 0;
        const auto scenario = reference::read_battle_data(tools::read_file(assets / content::world_conquest_file),
                                                          reference::PayloadKind::scenario);
        const auto world = reference::read_world_map(tools::read_file(assets / content::scenario_map_file(
            content::world_conquest_file, scenario.header)));
        expect(scenario.countries.size() == 32, "Unexpected playable country count");
        expect(world.width==216 && world.height==150,"World campaign dimensions changed");
        std::string opening_failures;
        const auto fiscal = fiscal_openings();
        for (int i = 0; i < static_cast<int>(scenario.countries.size()); ++i) {
            const auto operation=content::load_scenario_setup(content::world_conquest_file,i,
                [&](const auto& file){return tools::read_file(assets/file);});
            auto game = runtime::new_game(operation,world,catalog,"world-test",2,i,1805);
            std::cout << "Checking " << game.position.countries.at(i).name << std::endl;
            test_historical_cities(game);
            if (i == 0) {
                auto supply_game=game;
                std::ifstream orders(assets/"global/command-centers.txt");
                std::ostringstream centers;
                centers << orders.rdbuf();
                runtime::prepare_world_command(supply_game,centers.str());
                test_fast_forward(supply_game,catalog.definitions);
                test_field_supply(std::move(supply_game),catalog.definitions);
                test_rhine(game,catalog.definitions);
                test_river_approach(game,catalog.definitions,5716,1);  // Mainz
                test_river_approach(game,catalog.definitions,6370,1);  // Regensburg
                test_river_approach(game,catalog.definitions,6571,0);  // Pont Neuf, Seine
                test_river_approach(game,catalog.definitions,5056,2);  // Old London Bridge, Thames
                test_river_approach(game,catalog.definitions,11853,0); // Lugou Bridge, Yongding
            }
            if (i == 11) test_qing_investment(game,catalog.definitions);
            if (i == 1) test_overseas(game,catalog.definitions);
            if (game.position.countries.at(i).name == "che") test_lake_transport(game,catalog.definitions);
            const auto name=game.position.countries.at(i).name;
            try {
                test_opening_economy(game, catalog.definitions, i, fiscal.at(name));
                test_opening(std::move(game), catalog.definitions, i);
            } catch (const std::exception& failure) {
                opening_failures += name + ": " + failure.what() + "\n";
            }
            auto full = operation;
            content::set_world_domination(full);
            auto domination = runtime::new_game(full,world,catalog,"world-test",2,i,1805);
            expect(domination.battle.round_limit == 999 && domination.battle.victory_mode == 1,
                   "Full conquest must use original elimination rules");
            expect(!refresh_battle_result(domination.position, domination.battle), "Full conquest ended on entry");
            for (const auto& tile : domination.position.tiles)
                expect(!battle_objective_markers(tile).area, "Local objective leaked into full conquest");
            const auto player_group = domination.position.countries.at(i).relationship_group;
            for (auto& [id, country] : domination.position.countries) {
                if (country.relationship_group == player_group) continue;
                for (int tile : country.territory_order) {
                    domination.position.tiles.at(tile).unit.reset();
                    domination.position.tiles.at(tile).construction.reset();
                }
            }
            expect(refresh_battle_result(domination.position, domination.battle) && domination.battle.player_won == true,
                   "Eliminating the last opposing country must finish full conquest");
        }
        if (!opening_failures.empty()) throw std::runtime_error(opening_failures);
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}

