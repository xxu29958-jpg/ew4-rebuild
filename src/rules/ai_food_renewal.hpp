#pragma once

#include "algorithms/replenishment.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/decision_observer.hpp"
#include "rules/resources.hpp"
#include "rules/trade.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace ew4::rules {

// A conditional plan evaluated after paying for one proposed recruit.
// No additional future credit is counted as money already available.
class FoodRenewal {
    using Lot = algorithms::replenishment::Lot;
    using Purse = algorithms::replenishment::Purse;
    struct Account {
        int sector, spendable;
        std::vector<Lot> lots;
    };
    ResourceAmounts balance_{}, income_{};
    int country_ = -1, upkeep_ = 0;
    // Local to an immutable set of accounts, protected amounts and prices.
    // Do not carry this cache across issuances or state changes.
    mutable std::map<std::tuple<int, int, int, int>, algorithms::replenishment::Receipt> quotes_;
    std::vector<Account> accounts_;
    std::vector<std::pair<int, int>> choices_;

    algorithms::replenishment::Receipt quote(int shortage, int ceiling, int payer, int price) const {
        const auto key = std::tuple{shortage, ceiling, payer, price};
        if (auto old = quotes_.find(key); old != quotes_.end()) {
            note_operator(country_, "replacement_cached");
            auto known = old->second;
            known.comparisons = 0;
            return known;
        }
        std::vector<Purse> funds;
        funds.reserve(accounts_.size());
        for (const auto& a : accounts_) {
            const int local = std::max(0, a.spendable - (a.sector == payer ? price : 0));
            if (local > 0) funds.push_back({local, a.lots});
        }
        const auto answer = algorithms::replenishment::quote(shortage, ceiling, funds);
        note_operator(country_, "replacement_relax", static_cast<std::int64_t>(answer.comparisons));
        quotes_.emplace(key, answer);
        return answer;
    }

  public:
    FoodRenewal(const CombatSnapshot& board, int country, ResourceAmounts income, int upkeep)
        : balance_(board.countries.at(country).resources), income_(income), country_(country), upkeep_(upkeep) {
        if (!board.city_industry || !CandidateDecision::active(country)) return;
        const auto& owner = board.countries.at(country);
        note_operator(country, "replacement_sites", static_cast<std::int64_t>(owner.territory_order.size()));
        std::map<int, std::size_t> by_sector;
        for (int id : owner.territory_order) {
            // Enhanced campaign, actual ownership and command jurisdiction.
            if (!market_available(board, country, id, 2)) continue;
            const int sector = site_sector(board, id);
            const int cash = sector_funds(board, country, sector).money;
            const auto found = owner.theater_directives.find(sector);
            const int reserve = found == owner.theater_directives.end()
                ? 0 : std::max(0, found->second.budget_floor.money);
            if (cash <= reserve) continue;
            note_operator(country, "replacement_offers", 2);
            for (int offer : {2, 3}) {
                const auto q = quote_trade(board, country, id, offer);
                if (!q.affordable || q.cost.money > cash - reserve || q.cost.money <= 0 ||
                    q.received.food <= 0) continue;
                const auto [it, fresh] = by_sector.emplace(sector, accounts_.size());
                if (fresh) accounts_.push_back({sector, cash - reserve, {}});
                auto& lots = accounts_[it->second].lots;
                // Identical goods and common debit. This equivalence is
                // restricted to the current purchase subproblem.
                auto same = std::find_if(lots.begin(), lots.end(), [&](const Lot& l) {
                    return l.quantity == q.received.food;
                });
                if (same != lots.end() && same->price <= q.cost.money) continue;
                const Lot l{q.received.food, q.cost.money, static_cast<int>(choices_.size())};
                choices_.emplace_back(id, offer);
                if (same == lots.end()) lots.push_back(l);
                else *same = l;
            }
        }
    }

    struct Estimate {
        algorithms::replenishment::Runway closed;
        algorithms::replenishment::Receipt bill;
        bool funded() const noexcept {
            return bill.status == algorithms::replenishment::Status::covered;
        }
    };

    // Losing access now must still allow the next ordinary settlement.
    // In the stable case, price the full recurring gap against cash left
    // in the actual accounts, capped by one period of gross money income.
    // This is a one-cycle witness under stated conditions, not a forecast
    // of later cash allocation or a claim on future deliveries.
    Estimate assess(int payer, int price, int extra) const {
        if (extra < 0 || upkeep_ < 0 || extra > resource_cap - upkeep_) return {};
        const int use = upkeep_ + extra;
        const auto loss = algorithms::replenishment::runway(balance_.food, income_.food, use, resource_cap);
        if (!loss.valid || loss.recurring || !loss.paid || price < 0 || price > balance_.money ||
            accounts_.empty() || income_.money <= 0) return {loss, {}};
        const int ceiling = std::min(income_.money, balance_.money - price);
        return {loss, quote(loss.replacement, ceiling, payer, price)};
    }

    // Use only on an already requested purchase. The original authority
    // still requotes and settles each individual transaction.
    std::optional<std::pair<int, int>> first_purchase(int need) const {
        if (need <= 0 || need > resource_cap - balance_.food) return {};
        const auto bill = quote(need, balance_.money, -1, 0);
        if (bill.status != algorithms::replenishment::Status::covered || bill.first < 0) return {};
        return choices_.at(bill.first);
    }
};
} // namespace ew4::rules
