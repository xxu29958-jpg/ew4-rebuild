// Reads anonymous rosters and simultaneous batches. No random or game dependencies.
#include "cohort.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4::algorithms;
void require(bool x) { if (!x) throw std::logic_error("inconsistent assignment"); }

using Group = Cohort<4>;

void run(std::size_t n, std::size_t g, int periods) {
    require(n<=96 && g>0 && g<=32 && periods>0 && periods<=96);
    std::vector<Assignment> inventory(n);
    std::vector<Group> totals(g);
    for (auto& a : inventory) {
        auto& m = a.member;
        std::cin >> a.group >> m.current >> m.maximum >> m.flagged >> a.eligible >> a.type >> a.contribution;
        require(std::cin && totals.at(a.group).apply(a, true));
    }
    int transitions = 0;
    while (periods-- > 0) {
        int k = 0;
        std::cin >> k;
        require(k>=0 && k+transitions<=96);
        transitions+=k;
        std::vector<Reassignment> change(static_cast<std::size_t>(k));
        for(auto& m : change) std::cin >> m.id >> m.source >> m.destination >> m.contribution;
        require(std::cin.good());
        auto copy=inventory;
        auto prior=totals;
        const bool ok = reassign<4>(totals, inventory, change);
        if(!ok) require(prior==totals && copy==inventory);
        std::reverse(change.begin(), change.end());
        require(reassign<4>(prior,copy,change)==ok && prior==totals && copy==inventory);
        std::cout<<int(ok);
        for (const auto& account : totals) {
            const auto& r=account.roster;
            std::cout<<' '<<r.members<<' '<<r.current<<' '<<r.maximum<<' '<<r.flagged
                     <<' '<<per_thousand(r.current,r.maximum).value_or(-1)
                     <<' '<<per_thousand(r.flagged,r.members).value_or(-1)
                     <<' '<<account.credited<<' '<<account.eligible;
            for (const auto qty : account.by_type) std::cout<<' '<<qty;
            const auto interval=remaining_subset(account.credited,account.eligible,account.credited/3);
            require(interval.has_value());
            std::cout<<' '<<interval->lower<<' '<<interval->upper;
        }
        std::cout<<'\n';
    }
}
}

int main() try {
    int count=0;
    std::cin>>count;
    require(count>0 && count<=100000);
    for(int i=0;i<count;++i) {
        std::size_t n=0,groups=0;
        int periods=0;
        std::cin>>n>>groups>>periods;
        run(n,groups,periods);
    }
    std::cin>>std::ws;
    require(std::cin.eof());
    return std::cout.good()?0:3;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 2;
}
