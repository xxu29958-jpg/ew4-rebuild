#pragma once
#include "probe149.hpp"
#include <array>
#include <map>
#include <set>
#include <fstream>
#include <iomanip>

namespace projection151 {
inline std::array<double, 14> entries{};
inline double previous = 0;
inline void mark(int index, double value) {
    entries.at(index) += value - previous;
    previous = value;
}
inline void start(double commander, double coalition) {
    entries.fill(0);
    entries.at(0) = commander;
    entries.at(1) = coalition;
    previous = commander + coalition;
}
inline const std::set<int>& slots() {
    static const auto selected = [] {
        std::map<std::string, std::set<int>> rows;
        std::ifstream in("slots.tsv");
        std::string k;
        int slot;
        while (in >> k >> slot) rows[k].insert(slot);
        if (!in.eof() || rows.empty()) throw std::runtime_error("no requested indices");
        return rows;
    }();
    return selected.at(projection149::key);
}
}
