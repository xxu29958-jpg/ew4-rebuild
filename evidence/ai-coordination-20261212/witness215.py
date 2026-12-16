"""Install the full local-transition witness in an isolated source copy."""


def instrument(out):
    def edit(name, *changes):
        path = out / "src" / name
        text = path.read_text("utf8")
        for old, new, *count in changes:
            if text.count(old) != (count[0] if count else 1):
                raise ValueError((old, text.count(old), name))
            text = text.replace(old, new)
        path.write_text(text, "utf8", newline="\n")

    edit(
        "algorithms/ordered_terms.hpp",
        (
            "    class Sum {",
            """    bool agrees_with(const OrderedTerms& other) const {
        const auto same = [](double a, double b) {
            return std::isfinite(a) && a == b && std::signbit(a) == std::signbit(b);
        };
        if (!complete_ || !other.complete_ || sections_.size() != other.sections_.size() ||
            terms_.size() != other.terms_.size() || !same(initial_,other.initial_) || !same(final_,other.final_))
            return false;
        for (std::size_t i=0; i<sections_.size(); ++i) {
            const auto& a=sections_[i]; const auto& b=other.sections_[i];
            if (a.id!=b.id || a.offset!=b.offset || !same(a.prefix,b.prefix)) return false;
        }
        for (std::size_t i=0; i<terms_.size(); ++i) {
            const auto& a=terms_[i]; const auto& b=other.terms_[i];
            if (!same(a.weight,b.weight) || !same(a.operand,b.operand)) return false;
        }
        return true;
    }
    class Sum {""",
        ),
    )
    edit(
        "rules/theater_forward_model.hpp",
        (
            "struct AbstractTheaterWorld {",
            "struct AbstractTheaterWorld {\n    bool operator==(const AbstractTheaterWorld&) const = default;",
        ),
        (
            "struct ReachableActor {",
            "struct ReachableActor {\n    bool operator==(const ReachableActor&) const = default;",
        ),
    )
    edit(
        "rules/theater_forward_internal.hpp",
        (
            "    bool select(const AbstractTheaterWorld& source,",
            """    bool matches(const algorithms::OrderedTerms& reference) const {
        return !paid_.empty() && paid_.back().terms.agrees_with(reference);
    }
    bool select(const AbstractTheaterWorld& source,""",
        ),
    )
    call = "if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;"
    edit(
        "rules/theater_forward_model.cpp",
        ("#include <set>", "#include <set>\n#include <iostream>"),
        (call, "if (!pay_checked()) break;", 4),
        ("parts ? parts->record() : nullptr", "pending ? &direct : parts ? parts->record() : nullptr", 3),
        ("if (parts) parts->complete(sims.back(), shared);", "if (parts) confirm();", 3),
        (
            "    const auto composed = [&](int sector,",
            r"""    std::optional<SimulatedReaction> pending;
    bool checking = false;
    algorithms::OrderedTerms direct;
    const auto pay_checked = [&] {
        if (checking) throw std::logic_error("a certified response failed the direct rule");
        if (pending) {
            checking = true;
            return true; // verification only, independent of the participant's ledger
        }
        return search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated);
    };
    const auto confirm = [&] {
        auto& rx = sims.back();
        if (!checking) {
            parts->complete(rx, shared);
            return;
        }
        if (!pending || rx.actor != pending->actor || rx.response != pending->response ||
            rx.post_reaction_eval != pending->post_reaction_eval || rx.world != pending->world ||
            !parts->matches(direct))
            throw std::logic_error("full local transition does not match paid assembly");
        std::cout << "AUDIT\t" << nodes_evaluated << '\t' << rx.response.target_sector << '\t'
                  << rx.response.kind << '\t' << rx.actor.is_virtual << '\t'
                  << post_action_eval << '\t' << rx.post_reaction_eval << '\n';
        rx = std::move(*pending);
        pending.reset();
        checking = false;
    };
    const auto composed = [&](int sector,""",
        ),
        (
            "        sims.push_back(std::move(*r));",
            """        if (shared) {
            if (pending) throw std::logic_error("unverified");
            pending = std::move(r);
            return false;
        }
        sims.push_back(std::move(*r));""",
        ),
        (
            "    std::erase_if(sims,",
            """    if (pending || checking) throw std::logic_error("missing direct witness");
    std::erase_if(sims,""",
        ),
    )
