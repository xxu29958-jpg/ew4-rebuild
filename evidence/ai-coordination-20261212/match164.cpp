// Feed the portable comparison with real, matched, paid panels.
// Both sides use the same integer codes for each attribute.
#include "conditional_changes.hpp"
#include <iostream>
#include <string>
#include <utility>

namespace {
using Table = ew4::search::CompletionTable<5, std::string>;
std::vector<Table::Row> read_rows() {
    std::size_t count;
    if (!(std::cin >> count) || !count || count > 96) throw std::logic_error("bad panel");
    std::vector<Table::Row> rows(count);
    for (auto& r : rows) {
        std::cin >> r.slot >> r.value;
        for (int& value : r.attributes) std::cin >> value;
    }
    if (!std::cin) throw std::logic_error("short row");
    return rows;
}
}

int main() try {
    std::string id;
    int pick;
    while (std::cin >> id >> pick) {
        const Table before(id, read_rows());
        const auto source = read_rows();
        const Table after(id, source);
        const auto it = std::find_if(source.begin(), source.end(), [pick](const auto& r){return r.slot == pick;});
        if (it == source.end() || after.best().value != it->value) throw std::logic_error("bad pick");
        Table::Filter prefix{};
        for (std::size_t d = 0; d < prefix.size(); ++d) {
            const auto test = before.compare(after, prefix, d);
            const auto parent = test.parent.delta();
            if (!parent || test.propagated() != parent) throw std::logic_error("propagation");
            const auto& chosen = test.groups.at(it->attributes[d]);
            if (chosen.contribution(test.parent.before) != parent) throw std::logic_error("chosen path");
            std::cout << id << '\t' << d << '\t' << *parent << '\t';
            if (!chosen.before.value) {
                std::cout << "new\n";
                break;
            }
            const auto cost = std::int64_t{*test.parent.before.value} - *chosen.before.value;
            std::cout << cost << '\t' << chosen.delta().value() << '\n';
            prefix[d] = it->attributes[d];
        }
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
