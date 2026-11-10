#include "rules/trade.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace ew4::rules;
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
int main(int argc, char** argv) {
    try {
        require(argc == 2, "Expected original trade observations");
        std::ifstream input(argv[1]);
        std::string token;
        int version, count;
        input >> token >> version;
        require(token == "EW4-TRADE" && version == 1, "Invalid trade corpus");
        input >> token >> count;
        require(token == "CASES" && count == 160, "Incomplete trade corpus");
        int applied = 0;
        for (int i = 0; i < count; ++i) {
            int noble, business, offer, cost, succeeded;
            ResourceAmounts before, after;
            input >> token >> noble >> business >> offer >> cost >> before.money >> before.industry >> before.food
                  >> succeeded >> after.money >> after.industry >> after.food;
            require(input.good() && token == "CASE", "Malformed trade case");
            CombatSnapshot position{{1, 1}, {}, {}};
            position.tiles.resize(1);
            position.countries[0].resources = before;
            auto& tile = position.tiles[0];
            tile.active = true;
            tile.country = 0;
            tile.construction = ConstructionSnapshot{0, 1, -1, false, 1};
            if (noble >= 0) {
                tile.unit = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
                tile.unit->commander = CommanderSnapshot{0, {}, 0, {-1, -1}};
                tile.unit->commander->nobility_rank = noble;
                tile.unit->commander->abilities[5] = business;
            }
            const auto original = position;
            const auto quote = quote_trade(position, 0, 0, offer);
            const int quoted = offer < 4 ? quote.cost.money : offer % 4 < 2 ? quote.cost.industry : quote.cost.food;
            require(quoted == cost && quote.affordable == (succeeded != 0), "Original trade quote differs");
            require(!execute_trade(position, 0, 0, 3, offer) && position == original,
                    "Multiplayer gate changed state");
            require(!execute_trade(position, 1, 0, 4, offer) && position == original,
                    "Wrong country changed state");
            require(execute_trade(position, 0, 0, 4, offer) == (succeeded != 0), "Original trade result differs");
            auto expected = original;
            expected.countries.at(0).resources = after;
            require(position == expected, "Whole position differs after trade");
            applied += succeeded;
        }
        CombatSnapshot unavailable{{1, 1}, {}, {}};
        unavailable.tiles.resize(1);
        unavailable.countries[0].resources = {1000, 1000, 1000};
        unavailable.countries[1].resources = {1000, 1000, 1000};
        auto& tile = unavailable.tiles[0];
        tile.active = true;
        tile.country = 0;
        tile.construction = ConstructionSnapshot{0, 1, -1, false, 1};
        const auto valid = unavailable;
        require(!execute_trade(unavailable, 1, 0, 4, 0) && unavailable == valid,
                "Enemy market accepted or changed state");
        for (int facility : {0, 2, 3}) {
            tile.construction->facility = facility;
            const auto before = unavailable;
            require(!execute_trade(unavailable, 0, 0, 4, 0) && unavailable == before,
                    "Non-market facility accepted or changed state");
        }
        tile.construction.reset();
        const auto empty = unavailable;
        require(!execute_trade(unavailable, 0, 0, 4, 0) && unavailable == empty,
                "Empty territory accepted or changed state");
        input >> token >> std::ws;
        require(token == "END" && input.eof(), "Unexpected trade corpus tail");
        std::cout << "160 original trade quotes and exchanges matched; " << applied
                  << " applied, whole-state/cap/affordability/scene-gate assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
