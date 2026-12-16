// Compile with src/search alone. Different proposals can use the same time
// slot. A measured delay is feedback for all proposals using that slot.
#include "evolution.hpp"
#include "deferred_reviews.hpp"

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

void test_deferred_reviews() {
    using Window = DeferredReviews<int, Job, 8>;
    const auto better = [](const Job& a, const Job& b) { return view(a) < view(b); };
    // Higher shallow scores may lose after review. Observe all offers,
    // including repeated keys with a better tie-break or a later promotion.
    const std::array<Job, 10> stream{{
        {1, 9, 30}, {1, 8, 30}, {2, 2, 40}, {5, 4, 10}, {6, 2, 1},
        {3, 3, 20}, {4, 2, 11}, {5, 7, 50}, {3, 1, 20}, {0, 0, 60}
    }};
    const auto offer = [&](Window& w) {
        for (const auto& job : stream) w.consider(job.slot, job, better);
    };
    {
        Window w(5);
        offer(w);
        w.request(1, 0, true);
        w.request(2, 2, true);
        w.request(3, 0, true);
        w.request(4, 2, true);
        w.request(5, 0, true);
        w.paid(2, true);
        w.paid(0, true);
        w.paid(5, true); // an earlier refill consumed one slot
        int n = 0;
        const auto try_job = [&](Job& job) -> std::optional<int> {
            if (++n == 1) {
                check(job == Job{1, 8, 30}, "A cache hit may carry a better identity");
                return {};
            }
            check(n == 2 && job == Job{3, 1, 20}, "Insufficient history after filtering paid classes");
            return job.score = 18;
        };
        const auto result = w.finish(17, try_job);
        check(result && *result == Job{3, 1, 18} && n == 2, "Only a complete improvement may win");
        check(!w.finish(0, try_job) && n == 2, "The same credit was used twice");
    }
    {
        Window w(3);
        offer(w);
        w.request(6, 0, true);
        w.request(7, 0, true);
        w.request(8, 0, true);
        w.paid(0, true);
        int n = 0;
        check(!w.finish(8, [&](Job& job) -> std::optional<int> {
            check(job.slot == (++n == 1 ? 5 : 2), "Discarded class can re-enter");
            return 8;
        }) && n == 2, "Tie must leave incumbent unchanged");
    }
    {
        Window w;
        offer(w);
        w.request(11, 0, true);
        w.request(21, 2, true);
        w.request(12, 0, true);
        w.request(11, 0, true); // same proposal, rediscovered without its stored score
        w.request(22, 2, true);
        w.paid(0, true);
        w.paid(2, true);
        w.paid(3, true); // earlier replacement
        int calls = 0;
        const auto result = w.finish(3, [&](Job& job) -> std::optional<int> {
            ++calls;
            return job.score;
        });
        check(calls == 1 && result && result->slot == 5, "One identity charged again in a later round");
    }
    {
        Window w;
        offer(w);
        w.request(1, 0, true);
        w.request(2, 0, true); // one saved evaluation
        w.request(3, 5, false);
        w.refill(5); // a safeguard and a prior refill shared this answer
        w.paid(5, true);
        w.paid(0, true);
        int calls = 0;
        const auto extra = w.finish(0, [&](Job&) -> std::optional<int> { ++calls; return 1; });
        check(!extra && !calls, "A safeguard cannot subsidize an existing refill");
    }
    // The same two ordinary choices must be scheduled with or without
    // a protected review of the leading choice. Reuse it in place.
    for (int mode = 0; mode < 3; ++mode) {
        Window w(5);
        offer(w);
        if (mode == 2) w.request(3, 0, false);
        w.request(1, 0, true);
        w.request(2, 0, true);
        w.request(3, 0, true);
        if (mode) w.request(4, 5, false);
        w.paid(0, true);
        if (mode) w.paid(5, true);
        int n = 0;
        const auto next = w.finish(17, [&](Job& job) -> std::optional<int> {
            ++n;
            check(job.slot == (mode || n == 2 ? 2 : 5), "Safeguard shifted ordinary stream");
            return job.slot == 2 ? 19 : 4;
        });
        check(next && next->slot == 2 && n == (mode ? 1 : 2), "Wrong number of distinct reviews");
    }
    // Optional requests cover themselves exactly once. With no complete
    // repeat, or an existing refill, none of these ledgers may add a call.
    for (int fault = 0; fault < 10; ++fault) {
        Window w(fault == 7 ? 2 : (fault == 8 ? 9 : 6));
        offer(w);
        w.request(9, 0, true);
        w.request(10, 0, fault != 0);
        w.request(11, 1, false);
        w.request(12, 1, false);
        w.paid(0, fault != 1);
        if (fault != 2) w.paid(1, true);
        if (fault == 3) w.paid(0, true);
        if (fault == 4) w.paid(5, true);
        if (fault == 5) w.paid(5, false);
        if (fault == 6) w.request(13, 0, true);
        int n = 0;
        const auto result = w.finish(2, [&](Job&) -> std::optional<int> { ++n; return 3; });
        check(n == (fault == 9) && bool(result) == (fault == 9), "Wrong review budget");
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
    test_deferred_reviews();
    std::cout << "39366 feedback cases, breeding, optional variants and finalist budgets passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
