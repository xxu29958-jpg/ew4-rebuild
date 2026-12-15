#include <chrono>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <bit>
#include <cstdio>
namespace projection_meter {
using Clock = std::chrono::steady_clock;
struct Stats { std::int64_t full=0, part=0, n=0; };
inline std::array<Stats,3> phases{};
inline bool active = false;
inline bool same(float a,float b){return std::bit_cast<std::uint32_t>(a)==std::bit_cast<std::uint32_t>(b);}
template<int index,class Full,class Part,class Check>
auto measured(Full full, Part part, Check check) {
    if(!active)return part();
    auto& st = phases[index];
    decltype(full()) old{};
    decltype(part()) current{};
    const bool oldfirst=st.n%2==0;
    const auto started=Clock::now();
    if(oldfirst) old=full();
    else current=part();
    const auto middle=Clock::now();
    if(oldfirst) current=part();
    else old=full();
    const auto end=Clock::now();
    if(!check(old,current))std::terminate();
    const auto first=std::chrono::duration_cast<std::chrono::nanoseconds>(middle-started).count();
    const auto last=std::chrono::duration_cast<std::chrono::nanoseconds>(end-middle).count();
    st.full += oldfirst?first:last;
    st.part += oldfirst?last:first;
    ++st.n;
    return current;
}
inline void begin(){phases={};active=true;}
inline void finish(const char* key, Clock::duration elapsed){
    active=false;
    std::fprintf(stderr,"C\t%s\t%lld",key,
                 static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
    for(const auto& s:phases)std::fprintf(stderr,"\t%lld\t%lld\t%lld",static_cast<long long>(s.n),
                                       static_cast<long long>(s.full),static_cast<long long>(s.part));
    std::fprintf(stderr,"\n");
}
} // namespace projection_meter
