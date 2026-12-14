#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ew4::search {

// A source competes on its own score, not on the number of options it supplies.
// Inspect every source in order. Only a potential leader needs a feasibility
// check, and only the confirmed winner spends draws on individual options.
// The model owns the domain data and the lifetime of any prepared options.
template <class Model, class Random>
auto select_group(Model& model, Random& random) -> std::optional<typename Model::Choice> {
    std::optional<typename Model::Group> best;
    for (const auto& source : model.sources()) {
        auto group = model.screen(source);
        if (!group || (best && group->score <= best->score)) continue;
        if (model.prepare(*group)) best = std::move(group);
    }
    if (!best) return {};

    auto& options = model.options(*best);
    // Admission can consume random draws. Its evaluation order must be the
    // same on every host, even when several options are filtered out.
    auto kept = options.begin();
    for (auto it = options.begin(); it != options.end(); ++it) {
        if (!model.admit(*it, random)) continue;
        if (kept != it) *kept = std::move(*it);
        ++kept;
    }
    options.erase(kept, options.end());
    const auto count = options.size();
    if (!count) return {};

    // Preserve the model's discrete draw scale, including the single-option case.
    constexpr int scale = Model::tickets_per_option;
    static_assert(scale > 0);
    if (count > static_cast<std::size_t>((std::numeric_limits<int>::max)() / scale))
        throw std::length_error("Group draw exceeds the random source's range");
    const int index = random.draw(static_cast<int>(count) * scale) / scale;
    return model.propose(*best, options.at(index), random);
}

} // namespace ew4::search
