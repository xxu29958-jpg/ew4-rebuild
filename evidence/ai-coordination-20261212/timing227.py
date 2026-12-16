"""Make a Windows timing driver for uninstrumented Release libraries.
Uses the exact input and save coding of the observation build.
"""

from pathlib import Path
import sys

code = (Path(__file__).parent / "parents52-capture.cpp").read_text("utf8")
start = code.index("#ifdef OBSERVE_PARENTS")
main = code.index("int main(")
end = code.index('    std::cout<<"key')
head = (
    code[:start]
    + r"""
static std::uint64_t cycles(){
    ULONG64 ticks=0;
    if (!QueryThreadCycleTime(GetCurrentThread(),&ticks)) throw std::logic_error("thread cycles");
    return ticks;
}
"""
    + code[main:end]
)
body = r"""    std::string expected;
    std::cout << "key\tpass\tns\tcycles\tworking\n";
    while (std::cin >> key >> path >> hash >> enabled >> expected) {
        const auto bytes=tools::read_file(folder/path);
        if(sha(bytes)!=hash)throw std::logic_error("changed checkpoint");
        const auto orig=persistence::decode_game_save(bytes,cid,d);
        if (decision_observer || orig.format_version!=29 || enabled<1 || enabled>64)
            throw std::logic_error("configuration");
        for (int i=-1;i<enabled;++i) {
            auto state=orig.state;
            const auto a=cycles();
            const auto begin=Clock::now();
            runtime::advance_computer_play(state,d,AiPolicy::enhanced);
            const auto stop=Clock::now();
            const auto used=cycles()-a;
            if (sha(persistence::encode_game_save(state,orig.generation,d,orig.viewport))!=expected)
                throw std::logic_error("plan identity mismatch " + key);
            PROCESS_MEMORY_COUNTERS m{};
            if (!GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m)))return 4;
            if(i>=0)std::cout << key << '\t' << i << '\t'
                              << std::chrono::duration_cast<std::chrono::nanoseconds>(stop-begin).count()
                              << '\t' << used << '\t' << m.PeakWorkingSetSize << '\n';
        }
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
"""
with Path(sys.argv[1]).open("x", encoding="utf8", newline="\n") as f:
    f.write(head + body)
