#include "rules/platform_random.hpp"
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using ew4::rules::PlatformRandom;
void require(bool value,const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated platform random observations");
    return value;
}
void expect(std::istream& input,const std::string& value) {
    require(read<std::string>(input) == value,"Unexpected platform random token");
}
void embedded() {
    PlatformRandom random(0);
    require(random.next() == 2059215011 && random.next() == 2052119187 && random.next() == 2047820401,
            "Android zero seed is not preserved");
    for (int i = 0; i < 47; ++i) (void)random.next();
    const auto saved = random.state();
    std::array<int,100> sequence{};
    for (auto& value : sequence) value = random.next();
    random.restore(saved);
    require(random.draw(0) == 0 && random.state() == saved,"Zero divisor advanced random state");
    for (const auto value : sequence) require(random.next() == value,"Restored random stream differs");
    auto invalid = random.state();
    const auto before = invalid;
    invalid.rear = 31;
    bool rejected = false;
    try { random.restore(invalid); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && random.state() == before,"Invalid cursor changed state");
    for (int divisor : {1,6,100,-1,-6,std::numeric_limits<int>::min()}) {
        auto copy = random;
        require(random.draw(divisor) == copy.next() % divisor,"Signed divisor remainder differs");
    }
}
void original(std::istream& input) {
    expect(input,"EW4-PLATFORM-RANDOM");
    require(read<int>(input) == 1,"Wrong platform random version");
    expect(input,"SEEDS");
    require(read<int>(input) == 8,"Incomplete platform random seed coverage");
    const std::array<std::uint32_t,8> seeds{0,1,2,42,2147483646u,2147483647u,2147483648u,4294967295u};
    for (const auto seed : seeds) {
        expect(input,"SEED");
        require(read<std::uint32_t>(input) == seed,"Platform seed order differs");
        require(read<int>(input) == 1000,"Incomplete platform random output coverage");
        PlatformRandom random(seed);
        for (int index = 0; index < 1000; ++index) {
            if (random.next() != read<int>(input)) {
                throw std::runtime_error("Platform random differs at seed " + std::to_string(seed) + " draw " + std::to_string(index));
            }
        }
    }
    expect(input,"END");
    input >> std::ws;
    require(input.eof(),"Trailing platform random observations");
    std::cout << "8 seeds / 8000 Android libc outputs matched\n";
}
}
int main(int argc,char** argv) {
    try {
        embedded();
        if (argc == 2) {
            std::ifstream input(argv[1]);
            require(input.good(),"Cannot open platform random observations");
            original(input);
        } else if (argc != 1) throw std::invalid_argument("Usage: platform-random-test [observations]");
        std::cout << "Platform RNG state restoration and edge cases passed\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
