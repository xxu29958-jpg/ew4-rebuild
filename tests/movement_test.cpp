#include "rules/movement.hpp"
#include "rules/theater_reachability.hpp"
#include "content/combat_position.hpp"
#include "file_bytes.hpp"

#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
void require(bool condition, const std::string& label) {
    if (!condition) throw std::runtime_error(label);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated movement observation");
    return value;
}
void expect(std::istream& input, const std::string& expected) {
    require(read<std::string>(input) == expected, "Expected " + expected);
}
int count(std::istream& input, const char* token, int maximum) {
    expect(input, token);
    const int value = read<int>(input);
    require(value >= 0 && value <= maximum, "Invalid observation count");
    return value;
}
std::uint8_t read_byte(std::istream& input) {
    const int value=read<int>(input);
    require(value>=0 && value<=255,"Invalid byte in movement observation");
    return static_cast<std::uint8_t>(value);
}
CombatDefinitions definitions() {
    CombatDefinitions result;
    result.armies.push_back({0,ArmyCategory::infantry,0,1,5,0,1,1,100,6});
    result.terrain_movement[0] = 3;
    result.commanders[900] = {{1,-1,-1,-1}};
    result.items[900] = {0,0,4};
    return result;
}
CombatUnitSnapshot unit() {
    CombatUnitSnapshot result{0,100,100,0,0,0,{}};
    result.movement = 6;
    return result;
}
void check_terrain_entry() {
    auto defs = definitions();
    CombatSnapshot p{{2, 1}, {}, {}};
    p.countries[0] = {1, false, 0};
    p.tiles.resize(2);
    for (auto& t : p.tiles) {
        t.active = true;
        t.country = 0;
        t.movement_cost = 2;
    }
    p.tiles[0].unit = unit();
    const MovementQuery query{0, true, -1};
    for (const auto type : {ArmyCategory::infantry, ArmyCategory::cavalry, ArmyCategory::artillery,
                            ArmyCategory::navy, ArmyCategory::fort}) {
        defs.armies[0].category = type;
        const bool navy = type == ArmyCategory::navy;
        for (bool transport : {false, true}) {
            p.tiles[0].unit->transported = transport;
            p.tiles[0].terrain_id = navy || transport ? 1 : 0;
            for (bool water : {false, true}) {
                p.tiles[1].terrain_id = water ? 1 : 0;
                const bool expected = water ? navy || transport : !navy;
                const int cost = movement_entry_cost(p, defs, 1, 3, type, transport, false, query);
                const auto reachable = query_movement(p, defs, 0, query);
                require(permits_terrain_entry(type, transport, water) == expected && (cost >= 0) == expected &&
                            !reachable.path_to(1).empty() == expected, "Terrain projection and movement disagree");
            }
        }
    }
    require(terrain_entry(ArmyCategory::navy, false) == TerrainEntry::blocked &&
                terrain_entry(ArmyCategory::infantry, true) == TerrainEntry::requires_transport,
            "Terrain refusal must distinguish missing transport from permanent incompatibility");
}
void check_forecast_delay_boundary() {
    auto defs = definitions();
    defs.armies[0].category = ArmyCategory::cavalry;
    CombatSnapshot board{{2, 1}, {}, {}};
    board.dynamic_battlefield = true;
    board.countries[0] = {1, false, 0};
    board.countries[1] = {2, true, 0};
    board.tiles.resize(2);
    for (auto& t : board.tiles) t.active = true;
    board.tiles[0].country = 0;
    board.tiles[0].unit = unit();
    board.tiles[0].movement_cost = 3;
    auto& target = board.tiles[1];
    target.country = 1;
    target.installation = 0;
    target.installation_durability = 80;
    target.movement_cost = std::numeric_limits<int>::max();
    for (int visible : {0, 1}) {
        const std::vector<std::uint8_t> view{1, static_cast<std::uint8_t>(visible)};
        const MovementQuery q{0, true, 6, view, MovementVisibilityMode::fog_mask_units};
        const auto one = query_movement(board, defs, 0, q);
        require(one.nodes.size() == 2 && one.nodes[1].remaining == 6 - target.movement_cost,
                "Original first step must saturate the displayed cost");
        theater_search::ReachabilityCache planning(board, defs, view, 2);
        const auto& route = planning.route(0, 1);
        require(route.turns == 1 && route.tiles == one.path_to(1),
                "Multi-turn forecast disagrees on a delayed first step");
    }
}
void check_movement_visibility() {
    const auto defs = definitions();
    CombatSnapshot p{{2, 1}, {}, {}};
    p.city_industry = true;
    p.dynamic_battlefield = true;
    p.countries[0] = {1, false, 0};
    p.countries[1] = {2, true, 0};
    p.tiles.resize(2);
    for (auto& tile : p.tiles) tile.active = true;
    p.tiles[0].country = 0;
    p.tiles[0].unit = unit();
    auto& hidden = p.tiles[1];
    hidden.country = 1;
    const std::vector<std::uint8_t> seen{1, 1}, partial{1, 0}, short_mask{1};
    using Mode = MovementVisibilityMode;
    const MovementQuery direct{0, true, -1, partial, Mode::restrict_to_visible};
    const MovementQuery plan{0, true, -1, partial, Mode::fog_mask_units};
    const MovementQuery blind{0, true, -1, {}, Mode::fog_mask_units};
    const MovementQuery all{0, true, -1, partial, Mode::unrestricted};
    const MovementQuery observed{0, true, -1, seen};
    const auto price = [&](const MovementQuery& q) {
        return movement_entry_cost(p, defs, 1, 3, ArmyCategory::infantry, false, false, q);
    };
    for (int state : {0, 1, 2}) {
        if (state == 1) {
            hidden.installation = 0;
            hidden.installation_durability = 80;
        }
        if (state == 2) hidden.unit = unit();
        const int full = state == 0 ? 3 : state == 1 ? 6 : -1;
        require(price(all) == full && price(observed) == full && price({0, true, -1}) == full,
                "Authoritative and observed entry must use the actual occupancy and delay");
        require(price(direct) == -1 && query_movement(p, defs, 0, direct).destinations.empty(),
                "A hidden destination must be blocked before testing occupancy or works");
        require(price(plan) == 3 && price(blind) == 3, "Forecast disclosed hidden works or forces");
        auto ordinary = query_movement(p, defs, 0, plan);
        auto supplied = query_movement(p, defs, 0, unit(), blind);
        require(ordinary.destinations == std::vector<int>{1} && ordinary.nodes == supplied.nodes &&
                ordinary.destinations == supplied.destinations, "A supplied formation may cross public terrain");
        for (auto q : {direct, plan, blind})
            require(query_movement(p, defs, 1, q).nodes.empty(), "Hidden live origin disclosed a unit");
        require(query_movement(p, defs, 0, blind).nodes.empty(), "An empty strategic view is not omniscient");
        require(!query_movement(p, defs, 1, all).nodes.empty() == (state == 2),
                "Explicit unrestricted live lookup was masked");
    }
    auto rejects = [](auto inspect) {
        try { inspect(); }
        catch (const std::invalid_argument&) { return true; }
        return false;
    };
    for (Mode mode : {Mode::restrict_to_visible, Mode::fog_mask_units}) {
        const MovementQuery malformed{0, true, -1, short_mask, mode};
        require(rejects([&] { price(malformed); }) &&
                rejects([&] { query_movement(p, defs, 0, malformed); }) &&
                rejects([&] { query_movement(p, defs, 0, unit(), malformed); }),
                "All move lookups require a complete nonempty mask");
    }
    require(rejects([&] { theater_search::ReachabilityCache cache(p, defs, short_mask, 2); }),
            "Incomplete cache view was accepted");
    require(rejects([&] { price({0, true, -1, seen, static_cast<Mode>(99)}); }),
            "Unknown observation mode accepted");
    p.city_industry = false;
    require(price(blind) == -1 && !query_movement(p, defs, 0, blind).nodes.empty(),
            "Optional legacy view no longer defaults to full information");
}
void embedded() {
    check_movement_visibility();
    check_terrain_entry();
    check_forecast_delay_boundary();
    auto defs = definitions();
    CombatSnapshot position{{4,1},{},{}};
    position.countries[0] = {1,false,0};
    position.countries[1] = {2,true,0};
    position.tiles.resize(4);
    for (auto& tile : position.tiles) { tile.active = true; tile.movement_cost = 3; }
    position.tiles[0].unit = unit(); position.tiles[0].country = 0;
    position.tiles[1].unit = unit(); position.tiles[1].country = 0;
    const MovementQuery query{0,true,-1};
    auto result = query_movement(position,defs,0,query);
    require(result.destinations == std::vector<int>{2}, "Friendly traversal or occupied destination differs");
    require(result.path_to(2) == std::vector<int>({0,1,2}), "Path omits source or passes wrong tile");
    require(result.path_to(3).empty() && result.path_to(0).empty(), "Unreachable/source path fabricated");
    position.tiles[1].country = 1;
    require(query_movement(position,defs,0,query).destinations.empty(), "Enemy occupant crossed");
    require(query_movement(position,defs,0,{0,false,-1}).destinations == std::vector<int>({1,2}), "Planning occupancy override ignored");
    position.tiles[1].unit.reset();
    position.tiles[0].unit->movement = 1;
    result = query_movement(position,defs,0,query);
    require(result.nodes.size() == 2 && result.nodes[1].remaining == -2, "First step overspend lost");
    position.tiles[0].unit->movement = 6;
    position.tiles[1].river_edges = 8;
    require(query_movement(position,defs,0,query).destinations == std::vector<int>{1}, "Unbridged river did not consume budget");
    position.tiles[1].bridge_edges[2] = 8;
    require(query_movement(position,defs,0,query).destinations == std::vector<int>({1,2}), "Third bridge mask ignored");
    position.tiles[0].terrain_id = 1;
    position.tiles[0].unit->transported = true;
    result = query_movement(position,defs,0,{0,true,20});
    require(result.nodes[0].remaining == 2 && result.nodes[1].remaining == 0, "Sea transport budget or disembark differs");
    require(query_movement(position,defs,0,{{},true,-1}).destinations.empty(), "Absent active country treated as player");
    CombatSnapshot large{{70,70},{},position.countries};
    large.tiles.resize(4900);
    for (auto& tile:large.tiles) {tile.active=true;tile.movement_cost=3;}
    large.tiles[0].unit=unit();large.tiles[0].country=0;
    const auto limited=query_movement(large,defs,0,{0,true,10000});
    require(limited.nodes.size()==4000 && limited.capacity_reached,"Original search capacity is not explicit");
    try { (void)movement_entry_cost(position,defs,1,6,ArmyCategory::infantry,false,false,query); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Invalid direction accepted");
}
void reference(std::istream& input) {
    expect(input,"EW4-MOVEMENT"); require(read<int>(input) == 1,"Wrong observation version");
    expect(input,"LIB"); expect(input,"9bad696c7f3b2aa943e778cd11255eebf2c1c492ccc747383f9559f287b26b2b");
    const int cases = count(input,"CASES",10000);
    require(cases == 600,"Incomplete movement matrix");
    int total_nodes = 0, total_paths = 0, total_entries = 0;
    for (int sample = 0; sample < cases; ++sample) {
        try {
            expect(input,"CASE");
            const int source = read<int>(input), category = read<int>(input), movement = read<int>(input);
            const bool transport = read<int>(input) != 0;
            const int profile = read<int>(input);
            const bool check = read<int>(input) != 0;
            const int active = read<int>(input), override_budget = read<int>(input);
            auto defs = definitions();
            defs.armies[0].category = static_cast<ArmyCategory>(category);
            CombatSnapshot position{{7,7},{},{}};
            position.countries[0] = {1,false,0}; position.countries[1] = {2,true,0};
            position.tiles.resize(49);
            for (auto& tile : position.tiles) {
                tile.active = read<int>(input) != 0; tile.terrain_id = read<int>(input); tile.movement_cost = read<int>(input);
                tile.river_edges = read_byte(input); tile.sea_blocked_edges = read_byte(input);
                tile.bridge_edges[0] = read_byte(input);
                const int owner = read<int>(input);
                if (owner >= 0) { tile.country = owner; tile.unit = unit(); }
            }
            auto& source_unit = *position.tiles.at(static_cast<std::size_t>(source)).unit;
            source_unit.movement = movement; source_unit.transported = transport;
            if (profile) source_unit.commander = CommanderSnapshot{900,{},profile==1?1:0,{profile==3?900:-1,-1}};
            const MovementQuery query{active >= 0 ? std::optional<int>{active} : std::nullopt, check, override_budget};
            const auto result = query_movement(position,defs,source,query);
            const int node_count = count(input,"NODES",49);
            require(result.nodes.size() == static_cast<std::size_t>(node_count),"Node count differs");
            for (int index = 0; index < node_count; ++index) {
                const MovementNode expected{read<int>(input),read<int>(input),read<int>(input),read<int>(input)};
                require(result.nodes[static_cast<std::size_t>(index)] == expected, "Node/order/parent/budget differs at " + std::to_string(index));
            }
            const int destination_count = count(input,"DESTINATIONS",49);
            require(result.destinations.size() == static_cast<std::size_t>(destination_count),"Destination count differs");
            for (const auto id : result.destinations) require(id == read<int>(input),"Destination/order differs");
            const int path_count = count(input,"PATHS",49);
            require(path_count == node_count - 1,"Missing native paths");
            for (int index = 0; index < path_count; ++index) {
                const int target = read<int>(input), size = read<int>(input);
                const auto path = result.path_to(target);
                require(path.size() == static_cast<std::size_t>(size),"Path length differs");
                for (const auto id : path) require(id == read<int>(input),"Path differs");
            }
            require(count(input,"ENTRY",294) == 294,"Missing entry costs");
            for (int id = 0; id < 49; ++id) for (int direction = 0; direction < 6; ++direction) {
                const auto cost = movement_entry_cost(position,defs,id,direction,static_cast<ArmyCategory>(category),transport,profile==1||profile==3,query);
                require(cost == read<int>(input),"Entry cost differs at tile " + std::to_string(id));
            }
            total_nodes += node_count; total_paths += path_count; total_entries += 294;
        } catch (const std::exception& error) {
            throw std::runtime_error("Case " + std::to_string(sample) + ": " + error.what());
        }
    }
    expect(input,"END"); input >> std::ws; require(input.eof(),"Unexpected movement trailing data");
    std::cout << cases << " searches; " << total_nodes << " nodes; " << total_paths << " paths; " << total_entries << " entry costs matched\n";
}
void natural(std::istream& input, const char* catalog_path, const char* world_path, const char* save_path) {
    std::ifstream catalog_input(catalog_path);
    require(catalog_input.is_open(), "Cannot read catalog");
    const auto catalog = ew4::content::read_combat_catalog(catalog_input);
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(world_path));
    const auto battle = ew4::reference::read_saved_battle(ew4::tools::read_file(save_path)).battle;
    const auto position = ew4::content::initialize_combat_snapshot(battle, world, catalog);
    expect(input,"EW4-MOVEMENT-NATURAL"); require(read<int>(input)==1,"Wrong natural observation version");
    expect(input,"BASE"); expect(input,"d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288");
    expect(input,"WORLD"); require(read<int>(input)==position.grid.width && read<int>(input)==position.grid.height,"World differs");
    const MovementQuery query{read<int>(input),true,-1};
    const int tiles = count(input,"TILES",100000);
    require(tiles==position.grid.tile_count(),"Missing tile inputs");
    int units = 0;
    for (int id=0; id<tiles; ++id) {
        const auto& tile = position.tiles[static_cast<std::size_t>(id)];
        const std::array<int,10> values{tile.active?1:0,tile.terrain_id,tile.movement_cost,tile.river_edges,
            tile.sea_blocked_edges,tile.bridge_edges[0],tile.bridge_edges[1],tile.bridge_edges[2],tile.country.value_or(-1),tile.unit?1:0};
        for (std::size_t field=0; field<values.size(); ++field) {
            require(values[field]==read<int>(input),"Loaded tile " + std::to_string(id) + " field " + std::to_string(field) + " differs");
        }
        if (tile.unit) {
            ++units;
            require(tile.unit->movement==read<int>(input),"Loaded movement differs");
            require(static_cast<int>(tile.unit->transported)==read<int>(input),"Loaded transport differs");
            const bool geography=commander_has_skill(catalog.definitions,*tile.unit,1)||commander_has_item_function(catalog.definitions,*tile.unit,0);
            require(static_cast<int>(geography)==read<int>(input),"Loaded geography differs");
        }
    }
    const int queries=count(input,"QUERIES",10000);
    require(queries==units,"Missing unit query");
    int nodes_total=0,paths_total=0;
    for (int index=0; index<queries; ++index) {
        expect(input,"SOURCE"); const int source=read<int>(input);
        const auto result=query_movement(position,catalog.definitions,source,query);
        const int nodes=count(input,"NODES",4000);
        require(result.nodes.size()==static_cast<std::size_t>(nodes),"Natural node count differs at " + std::to_string(source));
        for (int i=0; i<nodes; ++i) {
            const MovementNode expected{read<int>(input),read<int>(input),read<int>(input),read<int>(input)};
            require(result.nodes[static_cast<std::size_t>(i)]==expected,"Natural node differs at " + std::to_string(source));
        }
        const int destinations=count(input,"DESTINATIONS",4000);
        require(result.destinations.size()==static_cast<std::size_t>(destinations),"Natural target count differs");
        for (const auto id:result.destinations) require(id==read<int>(input),"Natural target/order differs");
        const int paths=count(input,"PATHS",4000);
        require(paths==destinations,"Missing natural paths");
        for (int i=0; i<paths; ++i) {
            const int target=read<int>(input),size=read<int>(input);
            const auto path=result.path_to(target);
            require(path.size()==static_cast<std::size_t>(size),"Natural path length differs");
            for (const auto id:path) require(id==read<int>(input),"Natural path differs");
        }
        nodes_total+=nodes; paths_total+=paths;
    }
    expect(input,"END"); input>>std::ws;require(input.eof(),"Trailing natural data");
    std::cout << tiles << " loaded tiles; " << queries << " natural queries; " << nodes_total << " nodes; " << paths_total << " paths matched\n";
}
}
int main(int argc, char** argv) {
    try {
        embedded();
        if (argc == 2) {
            std::ifstream input(argv[1]); require(input.is_open(),"Cannot read movement observations"); reference(input);
        } else if (argc==6 && std::string(argv[1])=="--natural") {
            std::ifstream input(argv[2]);require(input.is_open(),"Cannot read natural observations");natural(input,argv[3],argv[4],argv[5]);
        } else require(argc == 1,"Expected optional movement observation or --natural input catalog world save");
        std::cout << "movement checks passed\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
