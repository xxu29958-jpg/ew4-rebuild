#pragma once

#include "panel_search.hpp"

#include <map>
#include <type_traits>
#include <utility>

namespace ew4::search {

// In an unrestricted strict visit a larger payment ceiling must not
// change even a later selection, width, annotation or evidence effect.
// A within-layer ordering guarantee alone is insufficient.
template<class Model>
bool tree_payments_only(const Model& model) {
    if constexpr (requires { model.tree_payments_only(); }) return model.tree_payments_only();
    else return false;
}

// A paired schedule has two monotone streams. The faster one can
// contribute a paid effect to the other on the same draw. No histories,
// choices or values cross this boundary. An adapter must opt in even if
// it already supports sharing on a panel.
template<class Model>
auto tree_round(Model& model, ReuseCost& cost) {
    if constexpr (requires { model.tree_round(cost); }) return model.tree_round(cost);
    else return IndependentRound{};
}

template<class Model>
class PairedReplies {
    using State = typename Model::State;
    using Round = decltype(tree_round(std::declval<Model&>(), std::declval<ReuseCost&>()));
    static constexpr bool enabled = !std::is_same_v<Round, IndependentRound>;
    struct Pending {
        // Both addresses must stay stable until the last consumer.
        ReuseCost cost{true};
        State state;
        Round round;

        Pending(Model& model, State&& after)
            : state(std::move(after)), round(tree_round(model, cost)) {}
    };
    std::map<int, Pending> entries_;

public:
    template<class Path, class Source, class Candidate, class Notes>
    auto play(Path& path, Model& m, const Source& original, Candidate& c, Notes& notes, int draw) {
        if constexpr (enabled) {
            if (entries_.contains(draw)) return project(path, m, original, c, notes);
        }
        return m.play(original, c, notes);
    }

    const State& open(Model& model, State& after, int draw, int next, bool paired, bool hold) {
        if constexpr (enabled) {
            if (paired) {
                // Widening may have skipped a draw. Expire only those
                // entries the second stream can never reach again.
                const int floor = std::min(draw, next);
                while (!entries_.empty() && entries_.begin()->first < floor)
                    entries_.erase(entries_.begin());
                if (draw >= next) {
                    return entries_.try_emplace(draw, model, std::move(after)).first->second.state;
                }
                if (auto it = entries_.find(draw); it != entries_.end())
                    it->second.cost = ReuseCost(hold, !hold);
            }
        }
        return after;
    }

    template<class Path>
    auto responses(Path& path, Model& m, int draw, const State& s, int base,
                   int limit, int& cursor, bool* cut) {
        if constexpr (enabled) {
            if (auto it = entries_.find(draw); it != entries_.end()) {
                auto& round = it->second.round;
                auto options = round.responses(path, m, s, base, limit, cursor, cut);
                round.finish(!*cut);
                return options;
            }
        }
        return path.responses(m, s, base, limit, cursor, cut);
    }

    int close(int draw, int next, bool complete) {
        if constexpr (enabled) {
            if (auto it = entries_.find(draw); it != entries_.end()) {
                const int hits = it->second.cost.hits();
                if (draw < next || !complete) entries_.erase(it);
                return hits;
            }
        }
        return 0;
    }
};

} // namespace ew4::search
