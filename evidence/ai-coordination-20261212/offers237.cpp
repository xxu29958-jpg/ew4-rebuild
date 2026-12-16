// Reconstruct only the posted bids missing from a recorded command tape.
// No new decisions. The supplied orders must clear and match every bill.
#include "rules.hpp"

#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) try {
    using namespace dispatch;
    if (argc != 2) return 2;
    const auto maps = read_networks(argv[1]);
    Key s;
    int root = 0;
    while (std::cin >> s) {
        const auto& g = maps.at((s >> 17) % maps.size());
        auto w = start(g,s,int(s & 1));
        while (!w.market.finished()) {
            const auto v = view(g,w);
            const auto& b = v.market;
            const auto& f = b.firms[b.actor()];
            std::cout << root << ' ' << b.turn << ' ' << b.actor() << ' ' << f.cash << ' ' << loading_limit;
            for (int k = 0; k < fleet; ++k) {
                for (int j = 0; j < batch; ++j) {
                    Manifest single = idle;
                    single[k] = b.jobs[j].id;
                    const auto q = quote(g,b,single);
                    if (q.status != Status::accepted) continue;
                    std::cout << ' ' << k << ' ' << j << ' ' << q.cost << ' ' << b.jobs[j].load << ' ' << b.jobs[j].fare;
                }
            }
            std::cout << '\n';
            int t, who, price;
            Manifest m{};
            if (!(std::cin >> t >> who >> m[0] >> m[1] >> m[2] >> price)) return 2;
            if (b.turn != t || b.actor() != who || quote(g,b,m).cost != price ||
                submit(g,w,{v.key,t,who,m}) != Status::accepted || !audit(w.market).empty())
                throw std::logic_error("dispatch drift");
        }
        ++root;
    }
    return root && std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
