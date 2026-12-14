// Compile with src/search alone. Different proposals can use the same time
// slot. A measured delay is feedback for all proposals using that slot.
#include "evolution.hpp"

#include <array>
#include <iostream>
#include <optional>
#include <stdexcept>

namespace {
using namespace ew4::search;

void check(bool condition, const char* message) {
    if (!condition) throw std::logic_error(message);
}

struct Job {
    int slot;
    int id;
    int score;
    bool operator==(const Job&) const = default;
};

struct Parent {
    const Job* genome;
    int rank;
    int key;
    bool operator<(const Parent& other) const {
        if (rank != other.rank) return rank > other.rank;
        return genome->id < other.genome->id;
    }
};

Parent view(const Job& job) { return {&job, job.score, job.slot}; }

template <class Sequence, class Slot>
int distinct(const Sequence& entries, int count, Slot slot) {
    std::array<bool, 3> seen{};
    for (int i = 0; i < count; ++i) seen.at(slot(entries[i])) = true;
    return static_cast<int>(std::count(seen.begin(), seen.end(), true));
}

void test_feedback() {
    // Exhaust the assignments of six jobs to three slots. Vary both
    // prefix lengths and promote or demote all copies of one slot.
    int cases = 0;
    for (int mask = 0; mask < 729; ++mask) {
        std::array<Job, 6> jobs{};
        int x = mask;
        for (int i = 0; i < 6; ++i, x /= 3) jobs[i] = {x % 3, i, 6 - i};
        const auto saved = jobs;
        for (int update : {-10, 10}) {
            auto feedback = [&](const Parent& p) -> std::optional<int> {
                if (p.key == 1) return update;
                return {};
            };
            for (int pool = 1; pool <= 6; ++pool) {
                for (int copied = 0; copied <= pool; ++copied) {
                    std::array<Parent, 7> ranked{};
                    rank_parents(std::span<const Job>(jobs.data(), jobs.size()), std::span<Parent>(ranked),
                                 copied, pool, view, feedback);
                    for (int count : {copied, pool}) {
                        const int a = distinct(jobs, count, [](const Job& j) { return j.slot; });
                        const int b = distinct(ranked, count, [](const Parent& p) { return p.key; });
                        check(b >= a, "Shared feedback displaced distinct options");
                    }
                    std::array<bool, 6> used{};
                    for (int i = 0; i < 6; ++i) {
                        const auto& p = ranked[i];
                        check(p.genome && !used.at(p.genome->id), "Lost a proposal");
                        used[p.genome->id] = true;
                        check(p.rank == (p.key == 1 ? update : p.genome->score), "Feedback crossed a slot boundary");
                    }
                    check(ranked[6].genome == nullptr && jobs == saved, "Feedback mutated the source or tail");
                    ++cases;
                }
            }
        }
    }
    check(cases == 39366, "Missing assignment cases");
}

struct Draws {
    int used = 0;
    int next_int(int limit) {
        check(limit == 2, "Tournament changed size");
        return used++ % 2;
    }
};

void test_schedule() {
    std::array<Job, 5> jobs{{{0, 0, 1}, {1, 1, 4}, {1, 2, 2}, {2, 3, 4}, {2, 4, 99}}};
    Draws rng;
    int reviewed = 0, rounds = 0, children = 0, special = 0;
    const auto better = [](const Job& a, const Job& b) { return view(a) < view(b); };
    const auto review = [&] {
        check(jobs[0].id == 1 && jobs[1].id == 3, "Review expected sorted leaders");
        jobs[1].score = 7;
        ++reviewed;
    };
    const auto select = [&](std::span<const Job> cur, std::span<Parent> ranked, int elites, int pool) {
        check(cur.size() == 4 && ranked.size() == 4 && elites == 1 && pool == 2, "Bad active range");
        check((rounds == 0 && !reviewed) || (rounds == 1 && reviewed == 1), "Wrong feedback round");
        rank_parents(cur, ranked, elites, pool, view, [](const Parent&) { return std::optional<int>{}; });
        ++rounds;
    };
    auto breed = [&](const Job& leader, bool last, const auto& pick) {
        ++children;
        if (last) {
            ++special;
            return Job{2, 22, 3};
        }
        const auto& a = pick();
        const auto& b = pick();
        check(a.id == leader.id && b.id == leader.id, "A tie must favor the first draw");
        return Job{0, 10 + children, 0};
    };
    // Keep two equal leaders for the first intermediate review.
    const auto ordinary = [&](const Job& leader, bool last, const auto& pick) {
        auto job = breed(leader, last, pick);
        if (children == 1) job = Job{2, 3, 4};
        return job;
    };
    evolve<Parent>(jobs, {4, 2, 1, 2, 1, false}, rng, better, review, select, ordinary);
    check(reviewed == 1 && rounds == 2 && children == 6 && special == 1 && rng.used == 20,
          "A variant must fit the original slots without consuming extra draws");
    check(jobs[0].id == 3 && jobs[0].score == 7 && jobs[4].score == 99, "Review did not steer selection");

    jobs[0].score = 4;
    jobs[1] = {1, 1, 4};
    evolve<Parent>(jobs, {4, 2, 1, 2, 0, true}, rng, better, review, select, ordinary);
    check(reviewed == 2 && jobs[0].id == 3 && rounds == 2 && children == 6 && rng.used == 20,
          "A complete population needs no breeding or parent draws");
    const auto saved = jobs;
    bool rejected = false;
    try {
        evolve<Parent>(jobs, {4, 2, 3, 2, -1, false}, rng, better, review, select, ordinary);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && jobs == saved && rng.used == 20, "Invalid limits must fail before selection");
}

void test_paired_spares() {
    // Failed eligibility still consumes a slot. A tie with the incumbent
    // or with the first improvement must not displace the earlier choice.
    for (unsigned first = 0; first <= 7; ++first)
    for (unsigned deep = 0; deep <= 7; ++deep) {
        unsigned attempts = 0, requests = 0;
        auto next = [&]() -> std::optional<unsigned> {
            const unsigned id = requests++;
            if (id == 5) return {};
            return id;
        };
        auto rate = [&](unsigned id) -> std::optional<int> {
            check(id == attempts++, "Reordered a trial");
            if (id == 0) return {};
            return id == 1 ? 9 : id < 4 ? 10 : 11;
        };
        const auto best = review_spares<unsigned>(first, deep, 9, next, rate);
        const auto paid = std::min(first, deep);
        check(attempts == std::min(paid, 5u) && requests == std::min(paid, 6u),
              "Used an unmatched credit or read beyond exhaustion");
        if (paid < 3) check(!best, "A tie must keep the incumbent");
        else check(best == (paid < 5 ? 2u : 4u), "Wrong best improvement");
    }
}

void test_refill() {
    std::array<Job, 6> selected{{{0, 9, 1}, {0, 5, 1}, {1, 3, 1}, {2, 7, 1}, {2, 6, 1}, {3, 0, 1}}};
    const std::array<Job, 3> ranked{{{1, 2, 1}, {4, 8, 1}, {5, 1, 1}}};
    const auto refill = [&](int ordinary) {
        return refill_finalists(selected, 6, ordinary, std::span<const Job>(ranked),
                                [](const Job& j) { return j.slot; },
                                [](const Job& a, const Job& b) { return a.id < b.id; });
    };
    const auto saved = selected;
    const auto result = refill(3);
    check(result.kept == 5 && result.added == 1 && selected[0].id == 5 && selected[2].id == 6 &&
          selected[3].slot == 3 && selected[4].slot == 4, "Only ordinary duplicate slots are reusable");
    selected = saved;
    check(refill(1).added == 0, "A duplicate extension cannot pay for another evaluation");
    selected = saved;
    check(refill(6).kept == 6 && selected[5].slot == 5, "Refill in candidate order");
}
} // namespace

int main() try {
    test_feedback();
    test_schedule();
    test_refill();
    test_paired_spares();
    std::cout << "39366 feedback cases, breeding, optional variants and finalist budgets passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
