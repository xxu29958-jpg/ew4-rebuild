// One observation per branch and original paid world. Offline changes only.
#include "conditional_changes.hpp"
#include "risk.hpp"
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <utility>
using namespace ew4::search;
using T = CompletionTable<6, int>;
using Rows = std::vector<T::Row>;
namespace {
void check(bool pass) { if(!pass) throw std::logic_error("mismatch"); }
bool contains(const T::Row& r, const T::Filter& h) {
    for(std::size_t j=0;j<h.size();++j) if(h[j] && *h[j]!=r.attributes[j])return false;
    return true;
}
void agree(const SupportedBest& s,const Rows& rows,const T::Filter& h) {
    std::vector<int> ids;
    std::optional<int> high;
    std::size_t count=0;
    for(const auto& r:rows) if(contains(r,h)) {
        ++count;
        if(!high || r.value>*high) high=r.value;
    }
    for(const auto& r:rows) if(contains(r,h)&&r.value==*high) ids.push_back(r.slot);
    check(s.count==count && s.value==high && s.winners==ids);
}
std::uint64_t tested=0, unsupported=0, introduced=0, removed=0, decreasing=0;
void check_change(const T& x,const T& y,const Rows& a,const Rows& b,T::Filter h,std::size_t axis) {
    auto current=x.compare(y,h,axis);
    agree(current.parent.before,a,h); agree(current.parent.after,b,h);
    check(current.propagated()==current.parent.delta());
    unsupported+=!current.parent.delta();
    decreasing+=current.parent.delta() && *current.parent.delta()<0;
    std::set<int> seen;
    for(const auto* bag:{&a,&b}) for(const auto& plan:*bag)
        if(contains(plan,h))seen.insert(plan.attributes[axis]);
    check(seen.size()==current.groups.size());
    for(int g:seen) {
        auto& part=current.groups.at(g);
        h[axis]=g;
        agree(part.before,a,h);agree(part.after,b,h);
        introduced+=!part.before.count; removed+=!part.after.count;
    }
    ++tested;
}
void all(const Rows& a,const Rows& b,int k,bool full) {
    T old(k,a), changed(k,b);
    std::set<T::Filter> visited;
    for(const auto* bag:{&a,&b}) for(const auto& r:*bag) {
        T::Filter filter{};
        for(std::size_t d=0;d<filter.size();++d) {
            if(visited.insert(filter).second)check_change(old,changed,a,b,filter,d);
            filter[d]=r.attributes[d];
        }
        if(full) for(std::size_t d=0;d<5;++d) {
            filter={};
            filter[(d+1)%5]=r.attributes[(d+1)%5];
            filter[(d+3)%5]=r.attributes[(d+3)%5];
            check_change(old,changed,a,b,filter,d);
        }
    }
}
void hidden() {
    int key,n;
    std::uint64_t counter=0;
    while(std::cin>>key>>n) {
        Rows a,b;
        for(int i=0;i<n;++i) {
            int before,after; T::Row m{},p{};
            std::cin>>m.slot>>before>>after>>m.value>>p.value;
            p.slot=m.slot;
            for(int& t:m.attributes)std::cin>>t;
            for(int& t:p.attributes)std::cin>>t;
            check(bool(std::cin));
            if(before)a.push_back(m);
            if(after)b.push_back(p);
        }
        all(a,b,key,true);
        ++counter;
    }
    check(std::cin.eof());
    std::cout<<counter<<" tables, ";
}
void assess() {
    const int hi=std::numeric_limits<int>::max();
    int key,n;
    while(std::cin>>key>>n) {
        int best; std::cin>>best;
        Rows rows;
        struct Input { std::vector<int> v; RiskAdjustment objective; };
        std::vector<Input> inputs;
        for(int i=0;i<n;++i) {
            T::Row r{};
            std::cin>>r.slot>>r.value;
            for(int& t:r.attributes) std::cin>>t;
            int m,risk,count,cost,credit;
            std::cin>>m>>risk>>count>>cost>>credit;
            check(m>0 && m<=96 && count>0 && bool(std::cin));
            auto weight=TailPreference{0.25,0.045,0.15,0.4}.weight(risk,count);
            std::vector<int> values(m);
            for(auto& v:values) std::cin>>v;
            RiskAdjustment obj{weight,cost,credit,18};
            check(summarize_risk(values,obj).total_score==r.value);
            inputs.push_back({std::move(values),obj});
            rows.push_back(r);
        }
        check(T(key,rows).best().value==best);
        for(int i=0;i<n;++i) {
            auto& v=inputs[i].v;
            const auto obj=inputs[i].objective;
            for(int j=0;j<int(v.size());++j) {
                const int orig=v[j];
                auto evaluate=[&](std::int64_t inc) {
                    auto sample=v;
                    const auto sum=static_cast<std::int64_t>(orig)+inc;
                    check(sum>=std::numeric_limits<int>::min() && sum<=hi);
                    sample[j]=static_cast<int>(sum);
                    return summarize_risk(std::move(sample),obj).total_score;
                };
                std::int64_t low=0, high=static_cast<std::int64_t>(hi)-orig;
                if(evaluate(high)<=best) high=-1;
                while(high>low+1) {
                    const auto mid=(low+high)/2;
                    if(evaluate(mid)>best)high=mid;else low=mid;
                }
                if(high>=0) check(evaluate(high-1)<=best && evaluate(high)>best);
                const int immediate=evaluate(8);
                const int fall=evaluate(orig>0?-std::min(8,orig-1):-8);
                int dropped=0;
                if(v.size()>1) {
                    auto short_list=v;short_list.erase(short_list.begin()+j);
                    dropped=summarize_risk(std::move(short_list),obj).total_score;
                }
                for(int alternate:{immediate,fall,high<0?rows[i].value:evaluate(high)}){
                    auto next=rows;next[i].value=alternate;
                    all(rows,next,key,false);
                }
                std::cout<<key<<' '<<rows[i].slot<<' '<<j<<' '<<immediate<<' '<<fall<<' '
                         <<high<<' '<<(high<0?0:evaluate(high))<<' '<<dropped<<'\n';
            }
        }
    }
    check(std::cin.eof());
}
}
int main(int argc,char**argv)try{
    std::ios_base::sync_with_stdio(false);std::cin.tie(nullptr);
    if(argc==1)assess();else if(argc==2 && std::string(argv[1])=="updates")hidden();else return 2;
    std::cerr<<tested<<" checks, "<<unsupported<<" unsupported, "<<introduced<<" new, "
             <<removed<<" gone, "<<decreasing<<" decreasing\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
