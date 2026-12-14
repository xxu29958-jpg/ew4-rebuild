#include "catalog.hpp"

#include "assignment.hpp"
#include "evolution.hpp"
#include "group_selection.hpp"
#include "permutation.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <span>
#include <tuple>

namespace dispatch {
namespace {

struct Menu {
    const Catalog& book;
    int choices(int van) const { return int(book.options[van].size()); }
    int secondary_choices(int van) const { return choices(van); }
    int groups() const { return 2; }
    int group(int k, int slot) const {
        const int id = book.options[k][slot];
        return id < 0 ? -1 : book.region[id % batch];
    }
    bool urgent(int k, int slot) const {
        int id = book.options[k][slot];
        const auto& b = book.observation.market;
        return id >= 0 && b.jobs[id % batch].due == b.day + 1;
    }
    // An order may not release a committed van within the same bid.
    int required(int, int) const { return -1; }
    bool releases(int, int, int) const { return false; }
    int offers(int, int) const { return -1; }
};

struct Genome {
    Manifest order{0, 1, 2}, primary{}, backup{}, loads = idle;
    int rank{};
    auto genes() { return search::Sequence<Manifest>{order, primary, backup}; }
    auto genes() const { return search::Sequence<const Manifest>{order, primary, backup}; }
};
bool better(const Genome& a, const Genome& b) {
    if (a.rank != b.rank) return a.rank > b.rank;
    return std::tie(a.loads, a.order, a.primary, a.backup) < std::tie(b.loads, b.order, b.primary, b.backup);
}
struct Parent {
    const Genome* genome{};
    int rank{};
    Manifest key{};
    bool operator<(const Parent& b) const {
        return rank != b.rank ? rank > b.rank : better(*genome, *b.genome);
    }
};

// Independent regional bid. Compare zones by demand first. Only the
// winning feasible zone draws a reachable assignment from its options.
struct Regional {
    const Catalog& book;
    struct Group {
        int zone, score;
        std::vector<Manifest> choices;
    };
    using Choice = Manifest;
    static constexpr int tickets_per_option = 1;
    struct Random {
        math::SplitMix64 stream;
        int draw(int n) { return stream.next_int(n); }
    };
    auto sources() const { return std::array{0, 1}; }
    std::optional<Group> screen(int zone) const { return Group{zone, book.pressure[zone], {}}; }
    bool prepare(Group& group) const {
        for (int k = 0; k < fleet; ++k) for (const auto& lane : book.lanes[k]) {
            if (!lane.admissible || lane.region != group.zone || lane.value <= 0) continue;
            Manifest m = idle;
            m[k] = lane.id;
            group.choices.push_back(m);
        }
        return !group.choices.empty();
    }
    auto& options(Group& group) const { return group.choices; }
    bool admit(const Manifest& m, Random&) const {
        return quote(book.map, book.observation.market, m).status == Status::accepted;
    }
    Choice propose(const Group&, const Manifest& chosen, Random&) const { return chosen; }
};

} // namespace

std::vector<Offer> generate(const Catalog& book, Cost& cost) {
    constexpr int size = 12;
    constexpr search::EvolutionSchedule schedule{size, 2, 3, 7, 1, false};
    math::SplitMix64 rng{math::mix64(book.observation.key ^ 0xdd68918dULL)};
    std::array<Genome, size> generation{};
    std::map<Manifest, int> reviewed;
    std::vector<Genome> history;
    Menu menu{book};
    auto score = [&](Genome& child) {
        child.loads = book.assemble(child.order, child.primary, child.backup);
        child.rank = book.merit(child.loads, false);
        ++cost.genomes;
        history.push_back(child);
    };
    Manifest order{0, 1, 2};
    for (int i = 0; i < size; ++i) {
        auto& child = generation[i];
        child.order = order;
        std::next_permutation(order.begin(), order.end());
        for (int k = 0; k < fleet; ++k) {
            const int n = menu.choices(k);
            child.primary[k] = i < 6 ? std::min(n - 1, 1) : rng.next_int(n);
            child.backup[k] = i < 6 ? std::min(n - 1, 2) : rng.next_int(n);
        }
        score(child);
    }
    auto review = [&] {
        for (int i = 0; i < schedule.parent_pool; ++i) {
            const auto& m = generation[i].loads;
            if (!reviewed.contains(m)) {
                reviewed.emplace(m, book.merit(m, true));
                ++cost.reviews;
            }
        }
    };
    auto rank = [&](std::span<const Genome> pop, std::span<Parent> parents, int elites, int pool) {
        search::rank_parents(pop, parents, elites, pool,
            [](const Genome& g) { return Parent{&g, g.rank, g.loads}; },
            [&](const Parent& p) -> std::optional<int> {
                auto known = reviewed.find(p.key);
                if (known != reviewed.end()) return known->second;
                return {};
            });
    };
    auto breed = [&](const Genome&, bool, auto select) {
        Genome child;
        const auto& a = select();
        const auto& b = select();
        search::recombine<2>(fleet, a.genes(), b.genes(), child.genes(), menu, {50, 70, 45, 40, 20, 0}, rng);
        score(child);
        return child;
    };
    search::evolve<Parent>(generation, schedule, rng, better, review, rank, breed);
    std::sort(history.begin(), history.end(), better);
    auto picked = generation;
    auto fill = search::refill_finalists(picked, ordinary_width - 1, ordinary_width - 1,
        std::span<const Genome>(history), [](const Genome& g) { return g.loads; }, better);
    cost.refills += fill.added;
    std::vector<Offer> out;
    std::map<Manifest, std::size_t> index;
    auto append = [&](Manifest loads, bool extra) {
        return search::insert_unique(out, index, proposal(book, loads, extra), [](const Offer& o) { return o.loads; });
    };
    for (int i = 0; i < fill.kept; ++i) append(picked[i].loads, false);
    append(idle, false);
    if (book.policy.extra) {
        Regional regional{book};
        Regional::Random r{{math::mix64(book.observation.key ^ 0xaa19ULL)}};
        if (auto extra = search::select_group(regional, r)) cost.group_offers += append(*extra, true);
    }
    return out;
}

} // namespace dispatch
