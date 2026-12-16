// C++20. Supply "paired <decimal>" and "external <decimal>" on stdin.
// No game definitions, planner or ground truth in the input.
#include "deadline.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr int size = dispatch::stops, last_minute = dispatch::Deadline::horizon, inf = last_minute + 1;
using Row = std::array<int, size>;
using Arc = std::pair<int,int>;
using Lists = std::array<std::vector<Arc>, size>;
struct Graph {
    int n;
    Row cap{}, release{};
    Lists out{}, in{};
    explicit Graph(int count) : n(count) { release.fill(inf); }
    void road(int u, int v, int dt) {
        if (dt == inf) return;
        out[u].emplace_back(v,dt);
        in[v].emplace_back(u,dt);
    }
};
void check(bool ok) {
    if (!ok) throw std::logic_error("inconsistent answer");
}
struct Rng {
    std::mt19937_64 engine;
    int operator()(int n) { return int(engine() % n); }
};
struct Stats {
    long long inputs{}, instances{}, targets{}, possible{}, definite{}, mixed{}, missed{}, refined{};
    long long joint{}, phantom{}, low{}, high{}, cuts{}, wrong{}, truncated{};
    long long pops[3]{}, scan[3]{}, nanos[3]{};
    void print(const char* name) const {
        std::cout << name << ' ' << inputs << ' ' << instances << ' ' << targets << ' ' << possible << ' '
                  << definite << ' ' << mixed << ' ' << missed << ' ' << refined << ' ' << joint << ' '
                  << phantom << ' ' << low << ' ' << high << ' ' << cuts << ' ' << wrong << ' ' << truncated;
        for (int i=0; i<3; ++i) std::cout << ' ' << pops[i] << ' ' << scan[i] << ' ' << nanos[i];
        std::cout << '\n';
    }
};

// Every legal arrival time, including positive cycles and dominated paths.
Row oracle(const Graph& g) {
    bool paid[last_minute+1][size]{};
    Row best;
    best.fill(inf);
    for (int u=0; u<g.n; ++u)
        if (g.release[u]<=g.cap[u]) paid[g.release[u]][u]=true;
    for (int t=0; t<=last_minute; ++t) for (int u=0; u<g.n; ++u) if (paid[t][u]) {
        best[u]=std::min(best[u],t);
        for (auto [v,dt] : g.out[u]) if (t+dt<=g.cap[v]) paid[t+dt][v]=true;
    }
    return best;
}

// All destinations in one forward sweep. Optional truncation never yields
// a negative outside the completed prefix.
Row forward(const Graph& g, int through, Stats& s, int method) {
    std::array<std::vector<int>,last_minute+1> q;
    Row dist;
    dist.fill(inf);
    auto relax=[&](int v, int t) {
        if (t<=g.cap[v] && t<=through && t<dist[v]) {
            dist[v]=t;
            q[t].push_back(v);
        }
    };
    for (int v=0; v<g.n; ++v) relax(v,g.release[v]);
    for (int t=0; t<=through; ++t) for (int u : q[t]) if (dist[u]==t) {
        ++s.pops[method];
        for (auto [v,dt] : g.out[u]) {
            ++s.scan[method];
            relax(v,t+dt);
        }
    }
    return dist;
}

std::optional<bool> reverse(const Graph& g, int target, Stats& s, int method,
                            int work, const Row* prefix=nullptr, int through=-1) {
    // Completed forward prefixes replace sources up to 'through'. Other
    // sources retain their original prices. No negative inference beyond it.
    return ew4::algorithms::has_connection<last_minute,size>(
        target,work,[](int v){return v;},[&](int v){return g.cap[v];},
        [&](int v)->std::optional<int> {
            ++s.pops[method];
            int t=prefix ? std::min(g.release[v],(*prefix)[v]) : g.release[v];
            if (t==inf) return {};
            return t;
        },
        [&](int v,auto add){
            if (prefix && (*prefix)[v]!=inf) return true; // best prefix is known
            if (prefix && g.cap[v]<=through) return true;
            for (auto [u,dt]:g.in[v]) {
                ++s.scan[method];
                add(u,dt);
            }
            return true;
        });
}

Row compare(const Graph& g,Stats& s) {
    const auto truth=oracle(g);
    ++s.instances;
    for (int m=0; m<3; ++m) {
        auto started=Clock::now();
        Row dist{};
        const int through=m==1 ? last_minute : 2;
        if (m) dist=forward(g,through,s,m);
        for (int v=0; v<g.n; ++v) {
            const bool yes=truth[v]!=inf;
            if (m==1) check(dist[v]==truth[v]);
            else {
                const auto got=reverse(g,v,s,m,g.n,m==2 ? &dist : nullptr,through);
                check(got==yes);
            }
        }
        s.nanos[m]+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-started).count();
    }
    Stats unused;
    for (int v=0; v<g.n; ++v) {
        auto got=reverse(g,v,unused,0,1);
        if (got) check(*got==(truth[v]!=inf));
        else ++s.truncated;
    }
    return truth;
}

struct World {
    Row cap{}, release{};
    std::vector<int> fee;
};
void paired(Rng& rnd, Stats& s) {
    ++s.inputs;
    const int n=2+rnd(5), b=1+rnd(8), count=1+rnd(4);
    std::vector<Arc> edges;
    const int links=1+rnd(n*n+1);
    for (int i=0; i<links; ++i) {
        const int u=rnd(n);
        edges.emplace_back(u,rnd(n));
    }
    std::vector<World> worlds(count);
    std::vector<Row> actual;
    for (auto& w:worlds) {
        for (int v=0; v<n; ++v) {
            w.cap[v]=rnd(3) ? b : rnd(b+1);
            w.release[v]=rnd(3) ? inf : rnd(b+2);
        }
        // The unit of correlation is a whole world, not an edge.
        for (int i=0; i<links; ++i) w.fee.push_back(rnd(4) ? 1+rnd(b+1) : inf);
    }
    auto bound=[&](int first,int last,bool optimistic) {
        check(first>=0 && first<last && last<=count);
        World x=worlds[first];
        for(int i=first+1;i<last;++i) {
            const auto& y=worlds[i];
            auto merge=[&](int& a,int other,bool upper){
                a=upper ? std::max(a,other) : std::min(a,other);
            };
            for(int v=0;v<n;++v) {
                merge(x.release[v],y.release[v],!optimistic);
                merge(x.cap[v],y.cap[v],optimistic);
            }
            for(int j=0;j<links;++j) merge(x.fee[j],y.fee[j],!optimistic);
        }
        Graph g(n);
        g.cap=x.cap; g.release=x.release;
        for(int j=0;j<links;++j) g.road(edges[j].first,edges[j].second,x.fee[j]);
        return compare(g,s);
    };
    for(int i=0;i<count;++i) actual.push_back(bound(i,i+1,true));
    const auto opt=bound(0,count,true), res=bound(0,count,false);
    std::vector<Row> may,must;
    // A fixed two-cell refinement, independent of the desired answer.
    for(int i=0;i<count;i+=2) {
        may.push_back(bound(i,std::min(i+2,count),true));
        must.push_back(bound(i,std::min(i+2,count),false));
    }
    for(int v=0;v<n;++v) {
        ++s.targets;
        auto can=[v](const Row& d){return d[v]!=inf;};
        bool any=std::any_of(actual.begin(),actual.end(),can);
        bool all=std::all_of(actual.begin(),actual.end(),can);
        bool some=std::any_of(may.begin(),may.end(),can);
        bool every=std::all_of(must.begin(),must.end(),can);
        check(can(res)<=every && every<=all && all<=any && any<=some && some<=can(opt));
        s.possible+=any; s.definite+=all; s.mixed+=any!=all;
        s.low+=can(res); s.high+=!can(opt);
        if (can(opt) && !can(res)) {
            ++s.missed;
            if (every || !some) ++s.refined;
        }
        // Deliberately invert the polarities to show which tests catch it.
        s.wrong+=(!can(res) && any) || (can(opt) && !all);
        for (int u=0;u<v;++u) {
            auto together=[&](const Row& d){return d[u]!=inf && can(d);};
            const bool joint=std::any_of(actual.begin(),actual.end(),together);
            const bool separate=any && std::any_of(actual.begin(),actual.end(),
                [u](const Row& d){return d[u]!=inf;});
            ++s.joint;
            s.phantom+=separate && !joint;
            check(!joint || std::any_of(may.begin(),may.end(),together));
        }
    }
}

void external(const dispatch::Network& net,Rng& rnd,Stats& s) {
    ++s.inputs;
    Graph g(size);
    dispatch::Deadline job;
    for(int i=0;i<2;++i) job.ready[i]=g.release[net.depot[i]]=rnd(8);
    for(int u=0;u<size;++u) {
        g.cap[u]=job.close[u]=rnd(21);
        net.expand(u,[&](int v,int dt){g.road(u,v,dt);});
    }
    const auto truth=compare(g,s);
    for(int v=0;v<size;++v) {
        ++s.targets;
        const bool ok=job.available(net,v);
        check(ok==(truth[v]!=inf));
        s.possible+=ok;
        bool naive=false;
        for(int i=0;i<2;++i) naive|=job.ready[i]+net.minutes(net.depot[i],v)<=job.close[v];
        check(!ok || naive);
        s.cuts+=naive && !ok;
    }
}
} // namespace

int main(int argc,char** argv) {
    if(argc!=2) return 2;
    const auto networks=dispatch::read_networks(argv[1]);
    Stats a,b;
    std::string kind;
    std::uint64_t seed;
    while(std::cin>>kind) {
        if(!(std::cin>>seed)) return 3;
        Rng rnd{std::mt19937_64(seed)};
        if(kind=="paired") paired(rnd,a);
        else if(kind=="external") for(const auto& net:networks) external(net,rnd,b);
        else return 4;
    }
    check(std::cin.eof() && a.inputs && b.inputs);
    std::cout<<"suite inputs graphs targets possible definite mixed abstain recovered pairs phantom always_yes always_no naive_failed polarity_failed interrupted reverse_pop reverse_scan reverse_ns forward_pop forward_scan forward_ns combined_pop combined_scan combined_ns\n";
    a.print("graphs"); b.print("roads");
}
