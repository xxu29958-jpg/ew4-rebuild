// Offline static-graph cost only. Input contains observed source and blocker
// ids in order, not an opponent, goal, or settlement. Keep all 187 outputs.
#include "distance_snapshot.hpp"
#include "graph.hpp"
#include "rules/hex_grid.hpp"

#include <array>
#include <chrono>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using Study = ew4::algorithms::DistanceSnapshot<int>;
using Table = std::vector<int>;
using Keys = std::pair<int,int>;
using Clock = std::chrono::steady_clock;
constexpr int n = 187;
struct Trial {
    const ew4::rules::HexGrid grid{17,11,false};
    std::array<Table,n> adjacent;
    std::vector<Study::Edge> edges;
    std::vector<Keys> events;
    std::map<int, Study> warm;
    ew4::algorithms::BoundedDistances from;
    Trial() {
        for (int v=0; v<n; ++v) for (int u : grid.neighbors(v)) if (u >= 0) {
            edges.push_back({v,u,2});
            adjacent[v].push_back(u);
        }
        int s,b;
        while (std::cin >> s >> b) {
            if (s < 0 || s >= n || b < -1 || b >= n || b == s) throw std::runtime_error("input");
            events.emplace_back(s,b);
            warm.try_emplace(s,context(s),n,edges);
        }
        if (warm.size()!=19 || events.size()!=1102) throw std::runtime_error("wrong tape");
    }
    Study::Context context(int s) const { return {7,s,8}; }
    Table direct(int s,int block) {
        Table out(n,-1);
        auto result = from.calculate(n,s,8,n,[&](int v,auto emit) {
            for (int u:adjacent[v]) if (u != block) emit(u,2);
        });
        for (auto [v,d] : result) out[v]=d;
        return out;
    }
    std::uint64_t run(int method, int width) {
        std::uint64_t sum=0;
        int start=-1,left=0;
        Table base;
        std::optional<Study> snap;
        for(auto [s,b]:events) {
            if(s!=start || left==0) {
                start=s;
                left=width;
                if(method==1) base=direct(s,-1);
                if(method==2) snap.emplace(context(s),n,edges);
            }
            --left;
            Table out;
            if (method==0) out=direct(s,b);
            if (method==1) out=(b>=0 && base[b]>=0)?direct(s,b):base;
            if (method>=2) {
                const auto& src = method==2?*snap:warm.at(s);
                out = src.revise(context(s), std::span<const int>(&b,b>=0?1:0))->distance;
            }
            for (int d:out) sum = (sum ^ (1u+static_cast<unsigned>(d))) * 1099511628211ULL;
        }
        return sum;
    }
};
}
int main() try {
    Trial t;
    std::vector<Keys> methods{{0,1},{3,58}};
    for(int w:{1,4,16,58}) for(int k:{1,2}) methods.emplace_back(k,w);
    std::map<Keys,std::vector<double>> times;
    const auto expected=t.run(0,1);
    for(int r=-2;r<31;++r){
        for(auto [m,w]:methods){
            auto begin=Clock::now();
            const auto h=t.run(m,w);
            auto end=Clock::now();
            if(h!=expected)throw std::runtime_error("different output");
            if(r>=0)times[{m,w}].push_back(std::chrono::duration<double,std::micro>(end-begin).count());
        }
        std::rotate(methods.begin(),methods.begin()+3,methods.end());
    }
    std::cout<<"checksum "<<expected<<" arcs "<<t.edges.size()<<'\n';
    for(auto& [a,row]:times){
        std::sort(row.begin(),row.end());
        std::cout<<a.first<<' '<<a.second<<' '<<row.at(15)<<' '<<row.at(29)<<'\n';
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
