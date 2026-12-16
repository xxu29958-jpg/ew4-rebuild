// Supply legacy254.hpp as the parent revision of algorithms/ordered_terms.hpp.
#include "algorithms/ordered_terms.hpp"
#define ew4 baseline
#include "legacy254.hpp"
#undef ew4
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>

using Then=baseline::algorithms::OrderedTerms;
using Now=ew4::algorithms::OrderedTerms;
using Row=std::array<double,12>;
template<class T>
double pass(T* book,int n,const Row& row){
    typename T::Sum total(0.75,book,row.size());
    int k=0;
    for(const auto v:row){
        total.begin(k);
        total+=v*0.125;
        if constexpr(std::is_same_v<T,Then>)total+=v+1.25;
        else if(k<n)total.add_claim(k/2,100,v,1.25);
        else total+=v+1.25;
        total.add_product(0.1725,v);
        ++k;
    }
    return total.finish();
}
template<class T>
double batch(std::array<Row,131>& rows,int m,int n,bool tape){
    double value=0;
    T ledger;
    for(int k=0;k<m;++k)value+=pass(tape?&ledger:nullptr,n,rows[k%rows.size()]);
    return value;
}
int main() {
    using Clock=std::chrono::steady_clock;
    std::mt19937 rng(254);
    std::array<Row,131> rows;
    for(auto& r:rows)for(auto& v:r)v=double(rng()%100);
    std::cout<<"size "<<sizeof(Then)<<' '<<sizeof(Now)<<' '<<sizeof(Then::Sum)<<' '<<sizeof(Now::Sum)<<'\n';
    const int n=100000;
    for(int k:{0,1,2,4,12})for(bool tape:{false,true})for(int j=0;j<16;++j){
        const bool legacy=j%4==0||j%4==3;
        const auto before=Clock::now();
        const auto total=legacy?batch<Then>(rows,n,k,tape):batch<Now>(rows,n,k,tape);
        const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-before);
        std::cout<<k<<' '<<tape<<' '<<legacy<<' '<<n<<' '<<elapsed.count()<<' '<<total<<'\n';
    }
}
