#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace ew4::search {

// One decision, one immutable rule context. Key must prove equality of
// the complete computation (including phase availability), not just of
// a rank, a destination or a hash. A proposal retains its own identity.
// All roles share a view, unit price bound for each component, and one
// scalar final comparison. Only ordinary shallow offers enter the stream.
// An answer for one key must apply, with the same rank, to every member.
// Additional work is scheduled only after all prior consumers have run.
template<class Key, class Proposal, std::size_t Capacity, class Identity = Key>
class DeferredReviews {
    struct Account {
        Key key;
        std::size_t ordinary = 0;
        bool paid = false, full = false, refill = false;
    };
    struct Request {
        Identity identity;
        std::size_t account;
        bool ordinary;
    };
    struct Offer {
        Key key;
        Proposal proposal;
    };
    std::array<Account, Capacity> accounts_{};
    std::array<Request, Capacity> requests_{};
    std::array<Offer, Capacity> offers_;
    std::size_t accounts = 0, offered = 0, requests = 0;
    std::size_t limit;
    bool settling = false, closed = false;

    Account* find(const Key& key) {
        for (std::size_t i = 0; i < accounts; ++i)
            if (accounts_[i].key == key) return &accounts_[i];
        return nullptr;
    }
    Account* open(const Key& key) {
        if (accounts == limit) {
            limit = 0; // inconsistent upper bound, no further work
            return nullptr;
        }
        auto& row = accounts_[accounts++];
        row.key = key;
        return &row;
    }
public:
    // Upper bound on original requests, including non-donating safeguards.
    explicit DeferredReviews(std::size_t bound = Capacity) : limit(bound <= Capacity ? bound : 0) {}
    DeferredReviews(const DeferredReviews&) = delete;
    DeferredReviews& operator=(const DeferredReviews&) = delete;

    // Feed every shallow score in stream order, including memo hits. Keep
    // the first representative on exact ties. A discarded class can still
    // enter later with a better representative. The cutoff never worsens.
    template<class Better>
    void consider(const Key& key, const Proposal& proposal, Better better) {
        if (!limit || settling || closed) return;
        if (offered == limit && !better(proposal, offers_[offered - 1].proposal)) return;
        std::size_t at = 0;
        while (at < offered && offers_[at].key != key) ++at;
        if (at < offered) {
            if (!better(proposal, offers_[at].proposal)) return;
        } else if (offered < limit) {
            ++offered;
        } else {
            --at;
        }
        while (at && better(proposal, offers_[at - 1].proposal)) {
            offers_[at] = offers_[at - 1];
            --at;
        }
        offers_[at] = {key, proposal};
    }

    // Register original obligations before compression. A carried result
    // that never needed a fresh call is not an obligation. A safeguard can
    // cover its own evaluation, but no number of copies creates a credit.
    // In particular, rediscovering the same identity in two rounds does
    // not create two independent original obligations.
    void request(const Identity& identity, const Key& key, bool ordinary) {
        if (!limit || closed) return;
        if (settling) {
            limit = 0;
            return;
        }
        for (std::size_t i = 0; i < requests; ++i) {
            if (requests_[i].identity == identity) {
                auto& row = accounts_[requests_[i].account];
                if (row.key != key) limit = 0;
                else if (ordinary && !requests_[i].ordinary) {
                    requests_[i].ordinary = true;
                    ++row.ordinary;
                }
                return;
            }
        }
        if (requests == limit) {
            limit = 0;
            return;
        }
        auto* row = find(key);
        if (!row) row = open(key);
        if (!row) return;
        requests_[requests++] = {identity, static_cast<std::size_t>(row - accounts_.data()), ordinary};
        if (ordinary) ++row->ordinary;
    }

    // Record any previous refill request, including one answered through
    // a safeguard. The safeguard may cover itself but never that refill.
    void refill(const Key& key) {
        if (!limit || closed) return;
        settling = true;
        auto* row = find(key);
        if (!row) row = open(key);
        if (row) row->refill = true;
    }

    // Charge every originally settled class, including earlier refills.
    // A smaller, nested memo (e.g. a shared suffix) keeps its own savings:
    // this ledger still charges the enclosing evaluation in full.
    void paid(const Key& key, bool full) {
        if (!limit || closed) return;
        settling = true;
        if (auto* row = find(key)) {
            if (row->paid) {
                limit = 0; // the caller did not prove one charge per class
                return;
            }
            row->paid = true;
            row->full = full;
        } else if (auto* extra = open(key)) {
            extra->paid = true;
            extra->refill = true;
        }
    }

    // At most one pass. Even an invalid attempt consumes its credit. The
    // number of paid classes plus the remaining credits cannot exceed the
    // original request bound, so the retained prefix contains enough
    // distinct runners-up whenever the complete history would have them.
    template<class Rank, class Evaluate>
    std::optional<Proposal> finish(Rank incumbent, Evaluate evaluate) {
        if (closed) return {};
        closed = true;
        if (!limit) return {};
        std::size_t saved = 0, spent = 0;
        for (std::size_t i = 0; i < accounts; ++i) {
            const auto& row = accounts_[i];
            if (!row.paid) return {};
            if (row.ordinary) {
                if (row.full) saved += row.ordinary - 1;
            } else if (row.refill) {
                ++spent;
            }
        }
        std::optional<Proposal> best;
        for (std::size_t i = 0; i < offered && spent < saved; ++i) {
            auto& item = offers_[i];
            if (const auto* prior = find(item.key)) {
                // A safeguard alone must not let the ordinary stream skip
                // its next choice. It has already competed, so consume the
                // position without paying for a second evaluation.
                if (!prior->ordinary && !prior->refill) ++spent;
                continue;
            }
            ++spent;
            if (auto rank = evaluate(item.proposal); rank && *rank > incumbent) {
                incumbent = *rank;
                best = item.proposal;
            }
        }
        return best;
    }
};

} // namespace ew4::search
