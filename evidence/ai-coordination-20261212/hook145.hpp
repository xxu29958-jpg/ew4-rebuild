#pragma once
#include "rules/theater_joint_tree.hpp"
#include <array>
#include <stdexcept>
#include <variant>

// Single-thread observer. Arm only for the first review on the current input.
// Route freezes just the portfolio scheduler. Phase capacity, search depth,
// widening during the tree traversal and the node cursor use the real cap.
namespace audit145 {
using namespace ew4::search;
struct Sink {
    int budget = 96, variant = 0, calls = 0, runs = 0;
    int stage = -1, screen = 0, probe = -1, prefix = 0;
    std::array<int, 8> gates{};
    std::vector<std::variant<Trial, Panel, TreeVisit>> entries;
    bool armed = false;
    void start(int b, int v) {
        if (armed || v < 0 || v > 2 || b < 1 || b > 2048) throw std::logic_error("invalid experiment");
        *this = {};
        budget = b;
        variant = v;
        armed = true;
    }
    int generate(int normal) {
        if (!armed) return normal;
        if (++calls != 1 || normal != 96) throw std::logic_error("unexpected review");
        return variant == 0 ? budget : normal;
    }
    int evaluate(int generated) const {
        return armed ? budget : generated;
    }
    int route(int actual) const {
        return armed && variant == 2 ? 96 : actual;
    }
    void count(int i) {
        if (armed) ++gates.at(static_cast<std::size_t>(i));
    }
};
inline Sink sink;
struct Observed : ew4::rules::JointDecisionTrace {
    void record(const Trial& t) { sink.entries.emplace_back(t); }
    void record(const Panel& p) { sink.entries.emplace_back(p); }
    void record(const TreeVisit& v) { sink.entries.emplace_back(v); }
};
} // namespace audit145
