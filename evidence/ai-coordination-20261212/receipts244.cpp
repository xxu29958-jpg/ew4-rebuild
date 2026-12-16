// Input consists only of released synthetic or projected receipts.
// Missing and censored entries are distinct even for a one-column panel.
#include "recourse.hpp"

#include <iostream>
#include <string>

using namespace ew4::search;

int main() try {
    RiskAdjustment risk{};
    unsigned count, width, limit;
    std::string name;
    while (std::cin >> name) {
        if (!(std::cin >> count >> width >> limit >> risk.tail_weight >> risk.transition_cost >>
              risk.information >> risk.information_cap) || count == 0 || width == 0) return 2;
        std::vector<RecourseLedger> panel;
        for (unsigned i = 0; i < count; ++i) {
            unsigned label;
            if (!(std::cin >> label)) return 2;
            auto& row = panel.emplace_back(RecourseLedger{i, label, {}});
            for (unsigned j = 0; j < width; ++j) {
                int value, state;
                if (!(std::cin >> state >> value) || state < -1 || state > 1) return 2;
                row.choices.emplace_back();
                if (state >= 0) row.choices.back() = RecourseReceipt{value, state == 1};
            }
        }
        const auto a = audit_recourse(panel, risk, limit);
        auto show = [](auto v) { return v ? std::to_string(*v) : "-"; };
        std::cout << name << ' ' << show(a.priced.value) << ' ' << show(a.upper) << ' '
                  << a.priced.evaluated << ' ' << a.priced.complete << ' ' << a.complete << ' '
                  << a.priced.winners.size();
        for (const auto& gap : a.gaps)
            std::cout << ' ' << gap.signal << ',' << gap.column << ',' << gap.missing << ',' << gap.upper;
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 2;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
