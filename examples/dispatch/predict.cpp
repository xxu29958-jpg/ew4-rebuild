#include "estimate.hpp"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

int main() try {
    using namespace dispatch;
    std::cout << schema << ' ' << relay_fit::training_sha256 << '\n' << std::setprecision(10);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream row(line);
        Inputs x{};
        for (auto& v : x) if (!(row >> v)) throw std::runtime_error("missing input");
        std::string extra;
        if (row >> extra) throw std::runtime_error("extra input");
        const auto y = estimate(x, true);
        if (!y.learned) throw std::runtime_error("invalid prediction");
        std::cout << y.on_time << ' ' << y.delay << ' ' << y.delay_sd << '\n';
    }
    if (std::cin.bad() || !std::cout) throw std::runtime_error("prediction I/O failed");
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
