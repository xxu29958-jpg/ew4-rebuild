#pragma once

#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_action.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <chrono>
#include <charconv>
#include <limits>
#include <set>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <optional>

namespace ew4::tools {
inline rules::OpeningDoctrine parse_doctrine_name(std::string_view name) {
    if (name == "balanced") return rules::OpeningDoctrine::balanced;
    if (name == "continental_push") return rules::OpeningDoctrine::continental_push;
    if (name == "defensive_depth") return rules::OpeningDoctrine::defensive_depth;
    if (name == "maritime_flank") return rules::OpeningDoctrine::maritime_flank;
    if (name == "coalition_support") return rules::OpeningDoctrine::coalition_support;
    throw std::invalid_argument("Unknown opening doctrine name: " + std::string(name));
}

inline rules::DoctrineWeightProfile parse_doctrine_weights(std::string_view csv) {
    std::array<std::int32_t, 8> w{};
    std::size_t idx = 0;
    std::size_t pos = 0;
    while (pos <= csv.size() && idx < 8) {
        const auto comma = csv.find(',', pos);
        const auto tok = comma == csv.npos ? csv.substr(pos) : csv.substr(pos, comma - pos);
        int val = 0;
        const auto [end, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
        if (ec != std::errc{} || end != tok.data() + tok.size() || val < 25 || val > 200) {
            throw std::invalid_argument("Doctrine weight must be an integer in [25, 200]");
        }
        w[idx++] = val;
        if (comma == csv.npos) break;
        pos = comma + 1;
    }
    if (idx != 8) throw std::invalid_argument("Expected exactly 8 comma-separated doctrine weights");
    return rules::DoctrineWeightProfile{w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]};
}

// The experiment operates on the executable's own parsed catalog in this process.
inline std::string apply_balance_trial(rules::CombatDefinitions& defs, std::string_view trial) {
    if (trial.empty() || trial == "standard") return {};
    std::ostringstream rows;
    bool has_rows = false;
    auto parse_int = [](std::string_view text, int lo, int hi) {
        int val = 0;
        const auto [end, err] = std::from_chars(text.data(), text.data() + text.size(), val);
        if (err != std::errc{} || end != text.data() + text.size() || val < lo || val > hi) {
            throw std::invalid_argument("Experiment integer parameter out of range");
        }
        return val;
    };
    auto set_seat = [&](int seat) {
        if ((defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat) ||
            (defs.ai_ablation.operator_trial.seat >= 0 && defs.ai_ablation.operator_trial.seat != seat)) {
            throw std::invalid_argument("Conflicting seat-only ablation country ids in compound trial");
        }
        defs.ai_ablation.only_country = seat;
    };
    auto scale = [&](std::string_view field, int id, int level, int percent, int& value) {
        const auto adjusted = (static_cast<std::int64_t>(value) * percent + 50) / 100;
        if (adjusted > std::numeric_limits<int>::max()) throw std::overflow_error("Trial exceeds the catalog field");
        rows << field << '\t' << id << '\t' << level << '\t' << value << '\t' << adjusted << '\n';
        has_rows = true;
        value = static_cast<int>(adjusted);
    };

    std::size_t start = 0;
    bool saw_v35_operators = false;
    while (start <= trial.size()) {
        const auto semi = trial.find(';', start);
        const auto clause = semi == trial.npos ? trial.substr(start) : trial.substr(start, semi - start);
        if (clause.empty() || clause == "standard") {
            if (semi == trial.npos) break;
            start = semi + 1;
            continue;
        }
        const auto split = clause.find('=');
        if (split == clause.npos) throw std::invalid_argument("Expected parameter=value");
        const auto key = clause.substr(0, split);
        const auto rhs = clause.substr(split + 1);

        if (key == "seat-v35-operators") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-operators=<seat>:<GU>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const auto bits = rhs.substr(colon + 1);
            auto& op = defs.ai_ablation.operator_trial;
            if (bits.size() != 2 || bits.find_first_not_of("01") != bits.npos || saw_v35_operators ||
                (op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat))
                throw std::invalid_argument("Invalid or conflicting V3.5 operator trial");
            saw_v35_operators = true;
            op.override_operators = true;
            op.seat = seat;
            op.mask = (bits[0] == '1' ? 2U : 0U) | (bits[1] == '1' ? 1U : 0U);
            rows << "ai_ablation.seat_v35_operators\t" << seat << "\t0\t00\t" << bits << '\n';
            has_rows = true;
        } else if (key == "seat-v35-zero-weight") {
            const int seat = parse_int(rhs, 0, 255);
            auto& op = defs.ai_ablation.operator_trial;
            if (!op.wavefront(seat) || op.zero_wavefront_weight)
                throw std::invalid_argument("Zero weight requires the same explicit enabled G trial");
            op.zero_wavefront_weight = true;
            rows << "ai_ablation.seat_v35_zero_weight\t" << seat << "\t0\t1\t0\n";
            has_rows = true;
        } else if (key == "seat-v35-min-root-visits") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-min-root-visits=<seat>:<0|1>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-min-root-visits");
            }
            op.seat = seat;
            op.min_canonical_root_visits = (enabled != 0);
            rows << "ai_ablation.seat_v35_min_root_visits\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-surge-expand") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-surge-expand=<seat>:<0|1>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-surge-expand");
            }
            op.seat = seat;
            op.surge_expand_targets = (enabled != 0);
            rows << "ai_ablation.seat_v35_surge_expand\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-reserve-probes" || key == "seat-v35-aid-expiry" ||
                   key == "seat-v35-stationary-reserve" ||
                   key == "seat-v35-local-orders" || key == "seat-v35-followup-check" || key == "seat-v35-static-foes" ||
                   key == "seat-v35-contact-once" || key == "seat-v35-own-forces" ||
                   key == "seat-v35-counter-skills" || key == "seat-v35-oep-reuse" ||
                   key == "seat-v35-objective-owner" || key == "seat-v35-repair-funds" ||
                   key == "seat-v35-fresh-objective" || key == "seat-v35-field-payer" ||
                   key == "seat-v35-legal-slots" || key == "seat-v35-aid-cap" || key == "seat-v35-plan-seed") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected " + std::string(key) + "=<seat>:<mode>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, key == "seat-v35-oep-reuse" ? 4 : 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat))
                throw std::invalid_argument("Conflicting seat for " + std::string(key));
            op.seat = seat;
            if (key == "seat-v35-aid-expiry") op.reconsider_expired_aid = enabled != 0;
            else if (key == "seat-v35-stationary-reserve") op.coord_handoff_stationary_reserve_guard = enabled != 0;
            else if (key == "seat-v35-reserve-probes") op.reclaim_radius_probes = enabled != 0;
            else if (key == "seat-v35-legal-slots") op.recover_rejected_slots = enabled != 0;
            else if (key == "seat-v35-aid-cap") op.filter_full_recipient = enabled != 0;
            else if (key == "seat-v35-fresh-objective") op.reset_changed_objective = enabled != 0;
            else if (key == "seat-v35-field-payer") op.fieldworks_check_payer = enabled != 0;
            else if (key == "seat-v35-contact-once") op.ignore_relocated_contacts = enabled != 0;
            else if (key == "seat-v35-own-forces") op.review_owned_formations = enabled != 0;
            else if (key == "seat-v35-followup-check") op.check_followup_attack = enabled != 0;
            else if (key == "seat-v35-local-orders") op.local_recruitment = enabled != 0;
            else if (key == "seat-v35-static-foes") op.retain_static_foes = enabled != 0;
            else if (key == "seat-v35-counter-skills") op.correct_counter_skills = enabled != 0;
            else if (key == "seat-v35-objective-owner") op.coord_handoff_stale_objective_ownership_guard = enabled != 0;
            else if (key == "seat-v35-repair-funds") op.repair_funding = enabled != 0;
            else if (key == "seat-v35-oep-reuse") op.oep_reuse_mode = enabled;
            else op.omit_plan_unit_ids = enabled != 0;
            std::string field(key);
            std::replace(field.begin(), field.end(), '-', '_');
            rows << "ai_ablation." << field << '\t' << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-staged-alloc") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-staged-alloc=<seat>:<0|1>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-staged-alloc");
            }
            op.seat = seat;
            op.staged_budget_alloc = (enabled != 0);
            rows << "ai_ablation.seat_v35_staged_alloc\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-staged-sig-div") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-staged-sig-div=<seat>:<0|1>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-staged-sig-div");
            }
            op.seat = seat;
            if (enabled && op.staged_screen_mode)
                throw std::invalid_argument("Choose one staged screening trial");
            op.staged_sig_diversity = (enabled != 0);
            rows << "ai_ablation.seat_v35_staged_sig_div\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-staged-screen") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-staged-screen=<seat>:<0|1|2>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int mode = parse_int(rhs.substr(colon + 1), 0, 2);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat))
                throw std::invalid_argument("Conflicting seat for seat-v35-staged-screen");
            if (mode && op.staged_sig_diversity)
                throw std::invalid_argument("Choose one staged screening trial");
            op.seat = seat;
            op.staged_screen_mode = mode;
            rows << "ai_ablation.seat_v35_staged_screen\t" << seat << "\t0\t0\t" << mode << '\n';
            has_rows = true;
        } else if (key == "seat-v35-reinforcement") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-reinforcement=<seat>:<0..63>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int mode = parse_int(rhs.substr(colon + 1), 0, 63);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat))
                throw std::invalid_argument("Conflicting seat for seat-v35-reinforcement");
            op.seat = seat;
            op.reinforcement_mode = mode;
            rows << "ai_ablation.seat_v35_reinforcement\t" << seat << "\t0\t0\t" << mode << '\n';
            has_rows = true;
        } else if (key == "seat-v35-coord-handoff") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-coord-handoff=<seat>:<0|1|2>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int mode = parse_int(rhs.substr(colon + 1), 0, 2);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-coord-handoff");
            }
            op.seat = seat;
            op.coord_handoff_contract = (mode != 0);
            op.coord_handoff_oep_relief = (mode == 2);
            rows << "ai_ablation.seat_v35_coord_handoff\t" << seat << "\t0\t0\t" << mode << '\n';
            has_rows = true;
        } else if (key == "seat-v35-psec-scsa") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-psec-scsa=<seat>:<0|1|2>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int mode = parse_int(rhs.substr(colon + 1), 0, 2);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-psec-scsa");
            }
            op.seat = seat;
            op.coord_handoff_psec_scsa_mode = mode;
            rows << "ai_ablation.seat_v35_psec_scsa\t" << seat << "\t0\t0\t" << mode << '\n';
            has_rows = true;
        } else if (key == "seat-v35-psec-defend-hold") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-psec-defend-hold=<seat>:<0|1|2>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int mode = parse_int(rhs.substr(colon + 1), 0, 2);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-psec-defend-hold");
            }
            op.seat = seat;
            op.coord_handoff_psec_defend_hold_mode = mode;
            rows << "ai_ablation.seat_v35_psec_defend_hold\t" << seat << "\t0\t0\t" << mode << '\n';
            has_rows = true;
        } else if (key == "seat-v35-reserve-elig") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-reserve-elig=<seat>:<0|1|2>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 2);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-reserve-elig");
            }
            op.seat = seat;
            op.coord_handoff_reserve_eligibility = (enabled != 0);
            op.coord_eligibility_reserves_only = (enabled == 2);
            rows << "ai_ablation.seat_v35_reserve_elig\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-v35-ally-reach") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-v35-ally-reach=<seat>:<0|1>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const int enabled = parse_int(rhs.substr(colon + 1), 0, 1);
            auto& op = defs.ai_ablation.operator_trial;
            if ((op.seat >= 0 && op.seat != seat) ||
                (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat)) {
                throw std::invalid_argument("Conflicting seat for seat-v35-ally-reach");
            }
            op.seat = seat;
            op.coord_handoff_ally_reachability = (enabled != 0);
            rows << "ai_ablation.seat_v35_ally_reach\t" << seat << "\t0\t0\t" << enabled << '\n';
            has_rows = true;
        } else if (key == "seat-style-weights") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-style-weights=<seat>:<w0..w7>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const auto w = parse_doctrine_weights(rhs.substr(colon + 1));
            auto& ov = defs.ai_ablation.seat_style_overrides[seat];
            ov.weights = w;
            ov.lock_profile = true;
            rows << "ai_ablation.seat_style_weights\t" << seat << "\t0\t100\t" << w.offense_tempo << '\n';
            has_rows = true;
        } else if (key == "seat-doctrine") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-doctrine=<seat>:<name>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const auto doc = parse_doctrine_name(rhs.substr(colon + 1));
            const bool existed = defs.ai_ablation.seat_style_overrides.contains(seat);
            auto& ov = defs.ai_ablation.seat_style_overrides[seat];
            ov.forced_doctrine = doc;
            if (!existed) ov.weights = rules::default_doctrine_profile(doc);
            ov.lock_profile = true;
            rows << "ai_ablation.seat_doctrine\t" << seat << "\t0\t0\t" << static_cast<int>(doc) << '\n';
            has_rows = true;
        } else if (key == "doctrine-preset") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected doctrine-preset=<name>:<w0..w7>");
            const auto doc = parse_doctrine_name(rhs.substr(0, colon));
            const auto w = parse_doctrine_weights(rhs.substr(colon + 1));
            defs.ai_ablation.doctrine_preset_overrides[doc] = w;
            rows << "ai_ablation.doctrine_preset\t" << static_cast<int>(doc) << "\t0\t100\t" << w.offense_tempo << '\n';
            has_rows = true;
        } else {
            const int percent = parse_int(rhs, 0, 1000);
            if (key == "recruit-gold") {
                for (auto& [id, card] : defs.cards)
                    if (card.kind == rules::CardKind::recruit) scale("cards.money", id, card.grade, percent, card.money);
            } else if (key == "cavalry-gold" || key == "artillery-gold" || key == "navy-gold") {
                const auto target_cat = key == "cavalry-gold"   ? rules::ArmyCategory::cavalry
                                      : key == "artillery-gold" ? rules::ArmyCategory::artillery
                                                                : rules::ArmyCategory::navy;
                for (auto& [id, card] : defs.cards) {
                    if (card.kind != rules::CardKind::recruit) continue;
                    bool match = false;
                    for (const auto& a : defs.armies) {
                        if (a.type == card.army_type && a.category == target_cat) { match = true; break; }
                    }
                    if (match) {
                        scale("cards.money", id, card.grade, percent, card.money);
                        scale("cards.industry", id, card.grade, percent, card.industry);
                    }
                }
            } else if (key == "upkeep-food") {
                for (std::size_t i = 0; i < defs.armies.size(); ++i) {
                    if (defs.armies[i].consumption > 0)
                        scale("armies.consumption", static_cast<int>(i), 0, percent, defs.armies[i].consumption);
                }
            } else if (key == "city-industry") {
                for (int b : {0, 1, 2, 3}) {
                    if (!defs.construction_income.contains(b)) continue;
                    auto& levels = defs.construction_income.at(b);
                    for (std::size_t i = 0; i < levels.size(); ++i)
                        scale("construction_income.industry", b, static_cast<int>(i + 1), percent, levels[i].industry);
                }
            } else if (key == "city-tax" || key == "farm-food") {
                const bool tax = key == "city-tax";
                const int building = tax ? 0 : 4;
                auto& levels = defs.construction_income.at(building);
                for (std::size_t i = 0; i < levels.size(); ++i)
                    scale(tax ? "construction_income.money" : "construction_income.food", building,
                          static_cast<int>(i + 1), percent, tax ? levels[i].money : levels[i].food);
                if (tax)
                    for (auto& [id, value] : defs.capital_tax) scale("capital_tax", id, 0, percent, value);
            } else if (key == "ablate-breach-seq") {
                defs.ai_ablation.disable_breach_sequencing = (percent > 0);
                rows << "ai_ablation.disable_breach_sequencing\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-combined-arms") {
                defs.ai_ablation.disable_breach_sequencing = (percent > 0);
                defs.ai_ablation.disable_combined_screen = (percent > 0);
                rows << "ai_ablation.disable_combined_arms\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-joint-tree") {
                defs.ai_ablation.disable_joint_tree = (percent > 0);
                rows << "ai_ablation.disable_joint_tree\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-stall-rot") {
                defs.ai_ablation.disable_stall_rotation = (percent > 0);
                rows << "ai_ablation.disable_stall_rotation\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "legacy-joint-eval") {
                defs.ai_ablation.legacy_joint_eval = (percent > 0);
                rows << "ai_ablation.legacy_joint_eval\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-dbn") {
                defs.ai_ablation.disable_dbn_belief = (percent > 0);
                rows << "ai_ablation.disable_dbn_belief\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-ismcts") {
                defs.ai_ablation.disable_ismcts_ensemble = (percent > 0);
                rows << "ai_ablation.disable_ismcts_ensemble\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-active-recon") {
                defs.ai_ablation.disable_active_recon = (percent > 0);
                rows << "ai_ablation.disable_active_recon\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-calibrated-combat") {
                defs.ai_ablation.use_lanchester_uncalibrated = (percent > 0);
                rows << "ai_ablation.use_lanchester_uncalibrated\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-scsa-subfronts") {
                defs.ai_ablation.disable_scsa_subfronts = (percent > 0);
                rows << "ai_ablation.disable_scsa_subfronts\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-oep-tactics") {
                defs.ai_ablation.disable_oep_tactics = (percent > 0);
                rows << "ai_ablation.disable_oep_tactics\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-flex-horizon") {
                defs.ai_ablation.disable_flexible_horizon = (percent > 0);
                rows << "ai_ablation.disable_flexible_horizon\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-asym-abstraction") {
                defs.ai_ablation.disable_asymmetric_abstraction = (percent > 0);
                rows << "ai_ablation.disable_asymmetric_abstraction\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ply1-only") {
                defs.ai_ablation.joint_ply1_only = (percent > 0);
                rows << "ai_ablation.joint_ply1_only\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "seat-ablate-breach-seq") {
                set_seat(percent);
                defs.ai_ablation.disable_breach_sequencing = true;
                rows << "ai_ablation.seat_breach_seq\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-combined-arms") {
                set_seat(percent);
                defs.ai_ablation.disable_breach_sequencing = true;
                defs.ai_ablation.disable_combined_screen = true;
                rows << "ai_ablation.seat_combined_arms\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-joint-tree") {
                set_seat(percent);
                defs.ai_ablation.disable_joint_tree = true;
                rows << "ai_ablation.seat_joint_tree\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-stall-rot") {
                set_seat(percent);
                defs.ai_ablation.disable_stall_rotation = true;
                rows << "ai_ablation.seat_stall_rot\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-legacy-joint-eval") {
                set_seat(percent);
                defs.ai_ablation.legacy_joint_eval = true;
                rows << "ai_ablation.seat_legacy_joint_eval\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-dbn") {
                set_seat(percent);
                defs.ai_ablation.disable_dbn_belief = true;
                rows << "ai_ablation.seat_dbn\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-ismcts") {
                set_seat(percent);
                defs.ai_ablation.disable_ismcts_ensemble = true;
                rows << "ai_ablation.seat_ismcts\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-active-recon") {
                set_seat(percent);
                defs.ai_ablation.disable_active_recon = true;
                rows << "ai_ablation.seat_active_recon\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-calibrated-combat") {
                set_seat(percent);
                defs.ai_ablation.use_lanchester_uncalibrated = true;
                rows << "ai_ablation.seat_calibrated_combat\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-scsa-subfronts") {
                set_seat(percent);
                defs.ai_ablation.disable_scsa_subfronts = true;
                rows << "ai_ablation.seat_scsa_subfronts\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-oep-tactics") {
                set_seat(percent);
                defs.ai_ablation.disable_oep_tactics = true;
                rows << "ai_ablation.seat_oep_tactics\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-flex-horizon") {
                set_seat(percent);
                defs.ai_ablation.disable_flexible_horizon = true;
                rows << "ai_ablation.seat_flex_horizon\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-asym-abstraction") {
                set_seat(percent);
                defs.ai_ablation.disable_asymmetric_abstraction = true;
                rows << "ai_ablation.seat_asym_abstraction\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ply1-only") {
                set_seat(percent);
                defs.ai_ablation.joint_ply1_only = true;
                rows << "ai_ablation.seat_ply1_only\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else {
                throw std::invalid_argument("Unknown experiment parameter");
            }
        }
        if (semi == trial.npos) break;
        start = semi + 1;
    }
    if (!has_rows) return {};
    return "catalog_field\tid\tlevel\toriginal\tcandidate\n" + rows.str();
}

inline void write_checkpoint(const std::filesystem::path& path, const runtime::GameState& game,
                             const rules::CombatDefinitions& defs,
                             const std::optional<persistence::BattleViewport>& viewport={},
                             std::uint64_t generation=1) {
    const auto data = persistence::encode_game_save(game,generation,defs,viewport);
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(path,std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
    file.close();
}

struct CommandTelemetry {
    int delegated = 0;
    int sector = -1;
    std::string unit_cat = "none";
    std::string tactical_class = "macro";
    std::string context_flags = "none";
};

inline std::string sanitize_tsv_field(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch == '\t' || ch == '\r' || ch == '\n') out.push_back(' ');
        else out.push_back(ch);
    }
    return out;
}

inline const char* merit_kind_name(rules::MeritEventKind kind) noexcept {
    switch (kind) {
    case rules::MeritEventKind::objective_captured: return "objective_captured";
    case rules::MeritEventKind::city_relieved: return "city_relieved";
    case rules::MeritEventKind::allied_support: return "allied_support";
    case rules::MeritEventKind::force_preserved: return "force_preserved";
    case rules::MeritEventKind::major_victory: return "major_victory";
    }
    return "major_victory";
}

inline const char* army_cat_short(rules::ArmyCategory cat) noexcept {
    switch (cat) {
    case rules::ArmyCategory::infantry: return "inf";
    case rules::ArmyCategory::cavalry: return "cav";
    case rules::ArmyCategory::artillery: return "art";
    case rules::ArmyCategory::navy: return "navy";
    case rules::ArmyCategory::fort: return "fort";
    }
    return "none";
}

// Deterministic, zero-RNG tactical classifier executed on the live pre-settlement board.
inline CommandTelemetry classify_command_telemetry(const rules::CombatSnapshot& pos,
                                                   const rules::CombatDefinitions& defs,
                                                   int country, bool delegated,
                                                   std::string_view raw_kind,
                                                   int source, int target, int card) {
    CommandTelemetry out{};
    out.delegated = delegated ? 1 : 0;
    const auto valid_tile = [&](int t) { return t >= 0 && static_cast<std::size_t>(t) < pos.tiles.size(); };

    const rules::CombatUnitSnapshot* src_unit = valid_tile(source) && pos.tiles[static_cast<std::size_t>(source)].unit
        ? &*pos.tiles[static_cast<std::size_t>(source)].unit
        : nullptr;
    const rules::CombatUnitSnapshot* dst_unit = valid_tile(target) && pos.tiles[static_cast<std::size_t>(target)].unit
        ? &*pos.tiles[static_cast<std::size_t>(target)].unit
        : nullptr;

    if (src_unit && src_unit->command_sector >= 0) out.sector = src_unit->command_sector;
    else if (valid_tile(source)) out.sector = rules::site_sector(pos, source);
    else if (valid_tile(target)) out.sector = rules::site_sector(pos, target);

    rules::ArmyCategory src_cat = rules::ArmyCategory::infantry;
    if (src_unit) {
        src_cat = defs.armies.at(src_unit->definition_index).category;
        out.unit_cat = army_cat_short(src_cat);
    }

    const bool is_move = (raw_kind == "1" || raw_kind == "move");
    const bool is_attack = (raw_kind == "3" || raw_kind == "10" || raw_kind == "attack" || raw_kind == "steady_attack");
    const bool is_card = (raw_kind == "4" || raw_kind == "card");
    const bool is_repair = (raw_kind == "17" || raw_kind == "repair");
    const bool is_end = (raw_kind == "end");

    std::vector<std::string> flags;
    auto add_flag = [&](const char* f) {
        if (std::find(flags.begin(), flags.end(), f) == flags.end()) flags.emplace_back(f);
    };
    auto join_flags = [&]() -> std::string {
        if (flags.empty()) return "none";
        std::string s = flags[0];
        for (std::size_t i = 1; i < flags.size(); ++i) {
            s.push_back('|');
            s += flags[i];
        }
        return s;
    };

    auto count_adj_hostiles = [&](int tile_id) {
        int cnt = 0;
        if (!valid_tile(tile_id)) return 0;
        for (int nb : pos.grid.neighbors(tile_id)) {
            if (!valid_tile(nb)) continue;
            const auto& nt = pos.tiles[static_cast<std::size_t>(nb)];
            if (nt.unit && rules::tile_hostile_to(pos, country, nt)) ++cnt;
        }
        return cnt;
    };
    auto count_adj_friendlies = [&](int tile_id, int exclude_tile = -1) {
        int cnt = 0;
        if (!valid_tile(tile_id)) return 0;
        for (int nb : pos.grid.neighbors(tile_id)) {
            if (!valid_tile(nb) || nb == exclude_tile) continue;
            const auto& nt = pos.tiles[static_cast<std::size_t>(nb)];
            if (nt.unit && nt.force_country() &&
                (*nt.force_country() == country || rules::countries_allied(pos, country, *nt.force_country()))) {
                ++cnt;
            }
        }
        return cnt;
    };
    auto has_pincer_at = [&](int enemy_tile, int attacker_tile) {
        if (!valid_tile(enemy_tile)) return false;
        const auto nbrs = pos.grid.neighbors(enemy_tile);
        for (int d = 0; d < 6; ++d) {
            if (nbrs[static_cast<std::size_t>(d)] != attacker_tile) continue;
            const int opp = nbrs[static_cast<std::size_t>((d + 3) % 6)];
            if (valid_tile(opp)) {
                const auto& ot = pos.tiles[static_cast<std::size_t>(opp)];
                if (ot.unit && ot.force_country() &&
                    (*ot.force_country() == country || rules::countries_allied(pos, country, *ot.force_country()))) {
                    return true;
                }
            }
        }
        return false;
    };

    if (is_end) {
        out.tactical_class = "macro";
        out.context_flags = "none";
        return out;
    }

    if (is_repair) {
        out.tactical_class = "fortified_defense";
        out.context_flags = "fortified_target|production";
        return out;
    }

    if (is_card) {
        if (card == 46) {
            out.tactical_class = "macro";
            out.context_flags = "embark_card|production";
            return out;
        }
        if (card >= 41 && card <= 43) {
            out.tactical_class = "fortified_defense";
            out.context_flags = "fortified_target|entrenched|production";
            return out;
        }
        if (defs.cards.contains(card) && defs.cards.at(card).kind == rules::CardKind::fortress) {
            out.tactical_class = "fortified_defense";
            out.context_flags = "fortified_target|fortress|production";
            return out;
        }
        out.tactical_class = "macro";
        out.context_flags = "production";
        return out;
    }

    if (is_attack && valid_tile(source) && valid_tile(target)) {
        const auto& st = pos.tiles[static_cast<std::size_t>(source)];
        const auto& dt = pos.tiles[static_cast<std::size_t>(target)];
        const bool dst_fortified =
            (dt.construction && dt.construction->type != 4) || dt.installation.has_value() ||
            (dst_unit && defs.armies.at(dst_unit->definition_index).category == rules::ArmyCategory::fort);
        const bool src_wounded = src_unit &&
            std::int64_t{src_unit->strength} * 100 <= std::int64_t{src_unit->maximum_strength} * 45;
        const bool dst_wounded = dst_unit && dst_unit->strength < dst_unit->maximum_strength;
        const int adj_fr = count_adj_friendlies(target);
        const bool geo_pincer = has_pincer_at(target, source) || (dst_unit && dst_unit->turns_isolated > 0);
        const bool amphib_fire =
            src_unit && src_unit->transported && src_cat != rules::ArmyCategory::navy &&
            st.terrain_id == 1 && dt.terrain_id != 1;
        const bool naval_bombardment =
            src_cat == rules::ArmyCategory::navy && dt.construction && dt.terrain_id != 1;
        const bool own_city_defense =
            (st.country == country && (st.construction || st.installation)) &&
            count_adj_hostiles(source) >= 1;

        // Independent physical board-state flags (evaluated orthogonally from tactical_class).
        add_flag("v6_obs");
        add_flag("combat");
        add_flag("frontline");
        if (dst_fortified) { add_flag("obs_fortified_site"); add_flag("fortified_target"); add_flag("city_fort"); }
        if (geo_pincer) { add_flag("obs_geometric_pincer"); add_flag("exposed_flank"); }
        if (adj_fr >= 2) add_flag("multi_axis");
        if (src_wounded) { add_flag("obs_low_hp"); add_flag("low_hp"); }
        if (naval_bombardment) add_flag("naval_bombardment");

        if (amphib_fire) {
            out.tactical_class = "amphibious_landing";
            add_flag("amphibious");
            add_flag("disembark");
        } else if (src_cat == rules::ArmyCategory::artillery || naval_bombardment ||
                   (dst_fortified && (src_cat == rules::ArmyCategory::navy || (dst_unit && dst_unit->strength >= 40)))) {
            out.tactical_class = "siege_breach";
            add_flag("siege_target");
        } else if (geo_pincer || adj_fr >= 2) {
            out.tactical_class = "encirclement_flank";
            add_flag("flank");
        } else if (own_city_defense && src_cat != rules::ArmyCategory::cavalry) {
            out.tactical_class = "fortified_defense";
        } else if (dst_wounded || raw_kind == "10" || raw_kind == "steady_attack" || adj_fr >= 1) {
            out.tactical_class = "focus_fire";
            add_flag("focus_fire");
        } else if (dst_fortified) {
            out.tactical_class = "siege_breach";
            add_flag("siege_target");
        } else {
            out.tactical_class = "focus_fire";
            add_flag("focus_fire");
        }
        out.context_flags = join_flags();
        return out;
    }

    if (is_move && valid_tile(source) && valid_tile(target)) {
        if (source == target) {
            out.tactical_class = "maneuver";
            out.context_flags = "none";
            return out;
        }
        const auto& st = pos.tiles[static_cast<std::size_t>(source)];
        const auto& dt = pos.tiles[static_cast<std::size_t>(target)];
        const int danger_before = count_adj_hostiles(source);
        const int danger_after = count_adj_hostiles(target);
        const bool src_wounded = src_unit &&
            std::int64_t{src_unit->strength} * 100 <= std::int64_t{src_unit->maximum_strength} * 50;
        int adj_hostile_strength = 0;
        for (int nb : pos.grid.neighbors(source)) {
            if (!valid_tile(nb)) continue;
            const auto& nt = pos.tiles[static_cast<std::size_t>(nb)];
            if (nt.unit && rules::tile_hostile_to(pos, country, nt)) adj_hostile_strength += nt.unit->strength;
        }
        const bool src_outnumbered = src_unit && adj_hostile_strength > src_unit->strength;
        const bool hostile_capture = dt.country && rules::countries_hostile(pos, country, *dt.country) &&
                                     (dt.construction || dt.objective == 1);
        const bool dst_fortified = (dt.construction && dt.construction->type != 4) || dt.installation.has_value();
        const bool disembark_land = src_unit && src_cat != rules::ArmyCategory::navy &&
                                    st.terrain_id == 1 && dt.terrain_id != 1;
        const bool sea_embark_or_transit = src_unit && src_cat != rules::ArmyCategory::navy &&
                                           dt.terrain_id == 1;
        const bool own_fort_dest = dt.country == country &&
                                   ((dt.construction && dt.construction->type != 4) || dt.installation.has_value());

        // Independent physical board-state flags (orthogonal to tactical_class).
        bool geo_pincer_move = false;
        bool multi_unit_contact = false;
        if (danger_after >= 1) {
            for (int nb : pos.grid.neighbors(target)) {
                if (!valid_tile(nb)) continue;
                const auto& nt = pos.tiles[static_cast<std::size_t>(nb)];
                if (nt.unit && rules::tile_hostile_to(pos, country, nt)) {
                    if (has_pincer_at(nb, target) || nt.unit->turns_isolated > 0) geo_pincer_move = true;
                    if (count_adj_friendlies(nb, source) >= 1) multi_unit_contact = true;
                }
            }
        }
        add_flag("v6_obs");
        if (src_wounded) { add_flag("obs_low_hp"); add_flag("low_hp"); }
        if (src_outnumbered) { add_flag("obs_outnumbered"); add_flag("outnumbered"); }
        if (dst_fortified) { add_flag("obs_fortified_site"); add_flag("fortified_target"); }
        if (geo_pincer_move) { add_flag("obs_geometric_pincer"); add_flag("exposed_flank"); }
        if (multi_unit_contact) add_flag("multi_axis");

        if (disembark_land) {
            out.tactical_class = "amphibious_landing";
            add_flag("amphibious");
            add_flag("disembark");
            if (hostile_capture) add_flag("city_capture");
            if (danger_after > 0) add_flag("frontline");
        } else if (danger_before >= 1 && danger_after < danger_before) {
            // Classified purely by disengagement geometry; suitability checks independent obs_low_hp|obs_outnumbered.
            out.tactical_class = "fighting_withdrawal";
            add_flag("withdrawal");
        } else if (hostile_capture) {
            out.tactical_class = dst_fortified ? "siege_breach" : "maneuver";
            add_flag("city_capture");
            add_flag("frontline");
        } else if (geo_pincer_move || multi_unit_contact) {
            out.tactical_class = "encirclement_flank";
            add_flag("frontline");
        } else if (own_fort_dest && (danger_after >= 1 || danger_before >= 1)) {
            out.tactical_class = "fortified_defense";
            add_flag("frontline");
        } else if ((src_cat == rules::ArmyCategory::cavalry || src_cat == rules::ArmyCategory::navy) &&
                   danger_before == 0 && danger_after == 0) {
            out.tactical_class = "recon_probe";
            add_flag("recon");
        } else {
            out.tactical_class = "maneuver";
            if (sea_embark_or_transit) add_flag(st.terrain_id != 1 ? "sea_embark" : "sea_transit");
            if (danger_after > 0 || danger_before > 0) add_flag("frontline");
            else add_flag("march");
        }
        out.context_flags = join_flags();
        return out;
    }

    out.tactical_class = "macro";
    out.context_flags = "production";
    return out;
}

// Measurements observe committed game state; their clocks and files never feed the AI.
class DuelRecord {
public:
    using Clock = std::chrono::steady_clock;
    // These are constants of this recording, including when the first acting country is an AI.
    static constexpr std::string_view identity_columns =
        "\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario";
    DuelRecord(const std::filesystem::path& directory, const std::string& scenario, int seat,
               std::optional<unsigned> seed, unsigned advisor_seed, const std::string& home, const std::string& away, bool domination,
               bool steady, int limit, const std::string& content,
               const std::string& tuning, const std::string& changes, bool paired_archive_columns = false)
        : directory_(directory), seat_(seat),
          identity_("\t" + std::to_string(seat) + "\t" + (seed ? std::to_string(*seed) : "") +
                    "\t" + std::to_string(advisor_seed) + "\t" + scenario) {
        if (!std::filesystem::create_directory(directory))
            throw std::runtime_error("Experiment output must be a new directory");
        const auto columns = paired_archive_columns ? std::string_view{} : identity_columns;
        if (paired_archive_columns) {
            identity_.clear();
            open(actors_, "unit-actions.tsv");
            actors_ << "step\tround\tseat\tunit_id\tsource\ttarget\tkind\n";
        }
        open(rows_, "rounds.tsv");
        open(commands_, "commands.tsv");
        open(cities_,"cities.tsv");
        open(isolated_,"isolated-forces.tsv");
        isolated_ << "round\tseat\tcountry\tunit_id\ttile\tarmy_type\tstrength\n";
        cities_ << "round\ttile\tprevious_seat\tnew_seat\theld_since\tstep\n";
        open(timing_, "timing.tsv");
        open(country_time_, "country-turns.tsv");
        country_time_ << "round\tcountry\tfirst_step\tnext_step\telapsed_us" << columns << '\n';
        open(theater_, "theater-metrics.tsv");
        theater_ << "round\tseat\tcountry\tdoctrine\tdirective_count\tassigned_reserves\tsupport_sector"
                 << "\tsupport_money\tsupport_industry\tisolated_units\tdisrupted_cities\thonors_count"
                 << "\tdiplomatic_events\thegemony_controlled\thegemony_total\thegemony_hold"
                 << "\tplayer_sector_units\tdelegated_units\tmerit_entries\tactive_wars"
                 << "\tadv_directives\tdef_directives\tcoastal_ops_active\tcross_theater_reserves\taid_given_total\n";
        std::ofstream meta;
        open(meta, "experiment.tsv");
        meta << "scenario\tseat\tseed\tplayer_policy\tenemy_policy\tdomination\tsteady\tobservation_rounds\tcontent\ttuning\tadvisor_seed\n"
             << scenario << '\t' << seat << '\t' << (seed ? std::to_string(*seed) : std::string{}) << '\t' << home << '\t' << away << '\t'
             << domination << '\t' << steady << '\t' << limit << '\t' << content << '\t' << tuning << '\t' << advisor_seed << '\n';
        if (!changes.empty()) {
            std::ofstream parameters;
            open(parameters,"catalog-changes.tsv");
            parameters << changes;
        }
        rows_ << "round\tseat\tcountry\tgold\tindustry\tfood\ttiles\tcities\tports\tunits\tships"
                 "\tstrength\tkills\tflags\tcity_gains\tcity_losses\tmission\tsector\ttarget\tissued\tdepot_stock\tmanufacturing\tin_transit\tequipped\tunits_created\tunits_removed\tdefeated\treserve_city\treserve_unit\treserve_tile\texpedition_transport\ttransport_tile\texpedition_ship\tship_tile" << columns << '\n';
        commands_ << "step\tround\tseat\tkind\tsource\ttarget\tcard\toffer\tdelegated\tsector\tunit_cat\ttactical_class\tcontext_flags" << columns << '\n';
        timing_ << "round\tplanning_ticks\tplanning_p95_us\tsettlements\tsettle_p95_us\telapsed_ms\n";
    }
    void command(int step, int round, int seat, const std::string& kind, int source, int target, int card, int offer,
                 const CommandTelemetry& tele = {}) {
        commands_ << step << '\t' << round << '\t' << seat << '\t' << kind << '\t' << source << '\t'
                  << target << '\t' << card << '\t' << offer << '\t'
                  << tele.delegated << '\t' << tele.sector << '\t' << tele.unit_cat << '\t'
                  << tele.tactical_class << '\t' << tele.context_flags << identity_ << '\n';
    }
    void actor(int step, int round, int seat, std::uint64_t id, int src, int dst, const std::string& kind) {
        if (id && actors_.is_open())
            actors_ << step << '\t' << round << '\t' << seat << '\t' << id << '\t' << src << '\t' << dst << '\t' << kind << '\n';
    }
    void country_boundary(int round, int country, int step) {
        if (round==timed_round_ && country==timed_country_) return;
        const auto now=Clock::now();
        if (timed_country_>=0) {
            country_time_ << timed_round_ << '\t' << timed_country_ << '\t' << first_step_ << '\t'
                          << step << '\t' << std::chrono::duration_cast<std::chrono::microseconds>(now-country_start_).count()
                          << identity_ << '\n';
        }
        timed_round_=round;
        timed_country_=country;
        first_step_=step;
        country_start_=now;
    }
    void observe_recruitment(const rules::CombatSnapshot& board, const rules::CombatDefinitions& defs,
                             int target, std::uint64_t before) {
        if (board.next_unit_identity == before) return;
        // A committed recruit (including a fortress) can disappear before the next snapshot.
        const auto& tile = board.tiles.at(target);
        const auto owner = tile.force_country();
        if (!tile.unit || tile.unit->identity != before || !owner)
            throw std::logic_error("Missing committed recruit at the purchase target");
        ++created_[*owner];
        prev_unit_ids_[*owner].insert(before);
        remember_unit(tile, defs);
    }
    void enable_exchanges() {
        open(exchanges_, "exchanges.tsv");
        exchanges_ << "step\tround\tseat\tsource\ttarget\tdefender\tactor\tvictim\tapplied"
                      "\tactor_hp\tvictim_hp\tactor_loss\tvictim_loss\n" << std::flush;
    }
    // Neither territory ownership nor the survivors identify the two original forces.
    struct Exchange {
        int step, round, seat, source, target, defender;
        std::uint64_t actor, victim;
        int actor_hp, victim_hp;
    };
    Exchange participants(const rules::CombatSnapshot& position, int step, int round,
                          int seat, int source, int target) const {
        if (!exchanges_.is_open()) return {};
        const auto& from = position.tiles.at(source);
        const auto& to = position.tiles.at(target);
        return {step, round, seat, source, target, to.force_country().value_or(-1),
                from.unit ? from.unit->identity : 0, to.unit ? to.unit->identity : 0,
                from.unit ? from.unit->strength : 0, to.unit ? to.unit->strength : 0};
    }
    void observe_attack(const rules::AttackResult& attack, const Exchange& pair) {
        if (exchanges_.is_open()) {
            if (!pair.step) throw std::logic_error("Missing pre-attack observation");
            const bool applied = attack.status == rules::AttackStatus::applied;
            int actor_loss = 0, victim_loss = 0;
            if (applied) {
                // Settlement orders the counter first, then the direct hit.
                // Measure damage before veteran recovery. Exclude collateral hits.
                const auto& counter = attack.damage_steps.at(0);
                const auto& direct = attack.damage_steps.at(1);
                if (counter.tile != pair.source || counter.unit_identity != pair.actor ||
                    direct.tile != pair.target || direct.unit_identity != pair.victim)
                    throw std::logic_error("Attack participants changed during settlement");
                actor_loss = std::min(counter.damage, pair.actor_hp);
                victim_loss = std::min(direct.damage, pair.victim_hp);
            }
            exchanges_ << pair.step << '\t' << pair.round << '\t' << pair.seat << '\t' << pair.source << '\t'
                       << pair.target << '\t' << pair.defender << '\t' << pair.actor << '\t' << pair.victim << '\t'
                       << applied << '\t' << pair.actor_hp << '\t' << pair.victim_hp << '\t'
                       << actor_loss << '\t' << victim_loss << '\n';
        }
        if (attack.status != rules::AttackStatus::applied) return;
        for (const auto& hit : attack.damage_steps) {
            auto it = unit_lineage_.find(hit.unit_identity);
            if (it != unit_lineage_.end())
                it->second.observe(hit.battles_fought, hit.cities_captured);
        }
    }
    void timed(bool planning, Clock::time_point start) {
        (planning ? planning_ : settlements_).push_back(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
    }
    void observe_cities(const runtime::GameState& game, int step) {
        for (int tile : city_tiles_) {
            const auto& site = game.position.tiles[tile];
            const int owner = site.construction && site.construction->type == 0 ? site.country.value_or(-1) : -1;
            if (owner == city_owner_[tile]) continue;
            cities_ << game.battle.round << '\t' << tile << '\t' << city_owner_[tile] << '\t'
                    << owner << '\t' << held_since_[tile] << '\t' << step << '\n';
            ++gains_[owner];
            ++losses_[city_owner_[tile]];
            held_since_[tile] = game.battle.round;
            city_owner_[tile] = owner;
        }
    }
    void snapshot(const runtime::GameState& game, const rules::CombatDefinitions& defs,
                  const rules::FrontOrder* advisor_order = nullptr) {
        const auto& p = game.position;
        if (city_owner_.empty()) {
            city_owner_.assign(p.tiles.size(),-1);
            held_since_.assign(p.tiles.size(),game.battle.round);
            for (int tile = 0; tile < p.grid.tile_count(); ++tile) {
                const auto& t = p.tiles[tile];
                if (!t.construction || t.construction->type != 0) continue;
                city_tiles_.push_back(tile);
                city_owner_[tile] = t.country.value_or(-1);
            }
        } else observe_cities(game,0);
        const auto hegemony = game.battle.entry_mode == rules::ConquestEntryMode::hegemony_objectives
            ? rules::evaluate_hegemony_progress(p, game.battle)
            : rules::HegemonyProgress{};
        // Owner-attributed force accounting strictly by `cell.force_country()` across the board
        // (eliminating allied-guest attribution corruption and capturing expeditionary forces abroad).
        struct OwnerForceStats {
            int units = 0;
            int ships = 0;
            int strength = 0;
            int equipped = 0;
            int isolated = 0;
            int unit_flags = 0;
            std::vector<int> tiles{};
            std::set<std::uint64_t> unit_ids{};
            int unidentifiable = 0;
        };
        std::map<int, OwnerForceStats> force_by_owner;
        for (int tile = 0; tile < static_cast<int>(p.tiles.size()); ++tile) {
            const auto& t = p.tiles[static_cast<std::size_t>(tile)];
            if (!t.unit) continue;
            const auto owner = t.force_country();
            if (!owner) continue;
            auto& fs = force_by_owner[*owner];
            ++fs.units;
            fs.strength += t.unit->strength;
            if (defs.armies.at(t.unit->definition_index).category == rules::ArmyCategory::navy) ++fs.ships;
            if (t.unit->equipment != rules::OrdnanceId::none) ++fs.equipped;
            if (t.unit->turns_isolated > 0) ++fs.isolated;
            fs.unit_flags += rules::battle_objective_markers(t).unit;
            fs.tiles.push_back(tile);
            if (t.unit->identity != 0) {
                fs.unit_ids.insert(t.unit->identity);
                remember_unit(t, defs);
            } else {
                ++fs.unidentifiable;
            }
        }
        for (const auto& [id, country] : p.countries) {
            const auto& order = id == seat_ && advisor_order ? *advisor_order : country.front;
            int reserve_tile = -1, transport_tile = -1, ship_tile = -1;
            int cities = 0, ports = 0, flags = 0, stock = 0, work = 0;
            int disrupted_cities = 0;
            bool has_recruitment_site = false;
            for (int i : country.territory_order) {
                const auto& t = p.tiles.at(static_cast<std::size_t>(i));
                if (t.industry_disrupted) ++disrupted_cities;
                if (t.construction && t.construction->type >= 0 && t.construction->type <= 3)
                    has_recruitment_site = true;
                flags += rules::battle_objective_markers(t).area;
                cities += t.construction && t.construction->type == 0;
                ports += t.construction && t.construction->type == 3;
                if (auto depot = p.depots.find(i); depot != p.depots.end()) {
                    stock += std::accumulate(depot->second.stock.begin(), depot->second.stock.end(), 0);
                    work += depot->second.production != rules::OrdnanceId::none;
                }
            }
            const auto fs_it = force_by_owner.find(id);
            const OwnerForceStats empty_fs{};
            const auto& fs = fs_it != force_by_owner.end() ? fs_it->second : empty_fs;
            const int units = fs.units;
            const int ships = fs.ships;
            const int strength = fs.strength;
            const int equipped = fs.equipped;
            const int isolated_units = fs.isolated;
            flags += fs.unit_flags;
            for (int tile : fs.tiles) {
                const auto& u = *p.tiles[static_cast<std::size_t>(tile)].unit;
                if (u.identity) {
                    if (u.identity == order.reserve_unit) reserve_tile = tile;
                    if (u.identity == order.expedition_transport) transport_tile = tile;
                    if (u.identity == order.expedition_ship) ship_tile = tile;
                }
            }
            if (!has_recruitment_site && units > 0) {
                for (int tile : fs.tiles) {
                    const auto& unit = p.tiles[static_cast<std::size_t>(tile)].unit;
                    if (unit) isolated_ << game.battle.round << '\t' << id << '\t' << country.name << '\t'
                                       << unit->identity << '\t' << tile << '\t'
                                       << defs.armies.at(unit->definition_index).type << '\t' << unit->strength << '\n';
                }
            }
            const int created = created_[id];
            int removed = 0;
            if (fs.unidentifiable == 0 && prev_unit_ids_.contains(id)) {
                for (const auto old_uid : prev_unit_ids_.at(id)) {
                    if (!fs.unit_ids.contains(old_uid)) ++removed;
                }
            } else if (fs.unidentifiable > 0) {
                const auto previous = unit_count_.find(id);
                removed = previous == unit_count_.end() ? 0 : std::max(0, previous->second + created - units);
            }
            prev_unit_ids_[id] = fs.unit_ids;
            unit_count_[id] = units;
            const auto& funds = country.resources;
            rows_ << game.battle.round << '\t' << id << '\t' << country.name << '\t' << funds.money << '\t'
                  << funds.industry << '\t' << funds.food << '\t' << country.territory_order.size() << '\t'
                  << cities << '\t' << ports << '\t' << units << '\t' << ships << '\t' << strength << '\t'
                  << std::accumulate(country.kills_by_type.begin(),country.kills_by_type.end(),0) << '\t'
                  << flags << '\t' << gains_[id] << '\t' << losses_[id] << '\t' << static_cast<int>(order.mission) << '\t' << order.sector << '\t'
                  << order.target << '\t' << order.issued_round << '\t' << stock << '\t' << work << '\t'
                  << std::count_if(p.consignments.begin(),p.consignments.end(),[&](const auto& c){return c.country==id;})
                  << '\t' << equipped << '\t' << created << '\t' << removed
                  << '\t' << rules::country_is_defeated(p,id) << '\t' << order.reserve_city << '\t'
                  << order.reserve_unit << '\t' << reserve_tile << '\t' << order.expedition_transport
                  << '\t' << transport_tile << '\t' << order.expedition_ship << '\t' << ship_tile << identity_ << '\n';
            int assigned_reserves = 0;
            int adv_directives = 0;
            int def_directives = 0;
            int cross_theater_reserves = 0;
            int coastal_ops_active = (order.expedition_ship != 0 || order.expedition_transport != 0) ? 1 : 0;
            for (const auto& [sec_id, dir] : country.theater_directives) {
                assigned_reserves += static_cast<int>(dir.assigned_reserves.size());
                if (dir.mission == rules::FrontMission::advance) ++adv_directives;
                else if (dir.mission == rules::FrontMission::defend) ++def_directives;
                for (const auto res_uid : dir.assigned_reserves) {
                    if (const auto dep_it = dir.reserve_departures.find(res_uid);
                        dep_it != dir.reserve_departures.end() &&
                        rules::site_sector(p, dep_it->second) != sec_id) {
                        ++cross_theater_reserves;
                    }
                }
            }
            int player_sector_units = 0;
            if (p.player_sector >= 0 && !country.ai_controlled) {
                for (int tile : fs.tiles) {
                    const auto& u = *p.tiles[static_cast<std::size_t>(tile)].unit;
                    const int usec = u.command_sector >= 0 ? u.command_sector : rules::site_sector(p, tile);
                    if (usec == p.player_sector) ++player_sector_units;
                }
            }
            const int delegated_units = std::max(0, units - player_sector_units);
            const int merit_entries = static_cast<int>(std::count_if(
                p.merit_ledger.begin(), p.merit_ledger.end(),
                [&](const auto& m) { return m.country == id; }));
            int active_wars = 0;
            for (const auto& [oid, onat] : p.countries) {
                (void)onat;
                if (oid != id && !rules::country_is_defeated(p, oid) && rules::countries_hostile(p, id, oid)) {
                    ++active_wars;
                }
            }
            const int honors_count = static_cast<int>(std::count_if(
                p.national_honors.begin(), p.national_honors.end(),
                [&](const auto& h) { return h.country == id; }));
            int dip_events = 0;
            int aid_given_total = 0;
            for (const auto& e : p.diplomatic_events) {
                if (e.actor_a == id || e.actor_b == id) ++dip_events;
                if (e.actor_a == id) aid_given_total += e.aid_transferred.money + e.aid_transferred.industry;
            }
            const int heg_ctrl = id == seat_ ? hegemony.controlled : 0;
            const int heg_tot = id == seat_ ? hegemony.total : 0;
            const int heg_hold = id == seat_ ? hegemony.hold_current : 0;
            theater_ << game.battle.round << '\t' << id << '\t' << country.name << '\t'
                     << rules::opening_doctrine_name(country.opening_doctrine) << '\t'
                     << static_cast<int>(country.theater_directives.size()) << '\t' << assigned_reserves << '\t'
                     << country.support_sector << '\t' << country.support_grant.money << '\t'
                     << country.support_grant.industry << '\t' << isolated_units << '\t' << disrupted_cities << '\t'
                     << honors_count << '\t' << dip_events << '\t' << heg_ctrl << '\t' << heg_tot << '\t'
                     << heg_hold << '\t' << player_sector_units << '\t' << delegated_units << '\t'
                     << merit_entries << '\t' << active_wars << '\t' << adv_directives << '\t'
                     << def_directives << '\t' << coastal_ops_active << '\t' << cross_theater_reserves << '\t'
                     << aid_given_total << '\n';
        }
        created_.clear();
        gains_.clear();
        losses_.clear();
        cities_.flush();
        rows_.flush();
        isolated_.flush();
        theater_.flush();
    }
    void finish_round(int round) {
        timing_ << round << '\t' << planning_.size() << '\t' << percentile(planning_) << '\t'
                << settlements_.size() << '\t' << percentile(settlements_) << '\t'
                << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-round_start_).count() << '\n';
        planning_.clear();
        settlements_.clear();
        round_start_ = Clock::now();
    }
    void checkpoint(const runtime::GameState& game, const rules::CombatDefinitions& defs, const char* filename) {
        write_checkpoint(directory_/filename,game,defs);
    }
    void complete(int steps, const runtime::GameState* game = nullptr,
                  const rules::CombatDefinitions* defs = nullptr) {
        if (exchanges_.is_open()) exchanges_.close();
        if (game) {
            const auto& p = game->position;
            if (defs) for (const auto& t : p.tiles) remember_unit(t, *defs);
            {
                std::ofstream merit_out;
                open(merit_out, "merit-ledger.tsv");
                merit_out << "round\tcountry\tcommander_id\tunit_identity\tkind\ttarget_tile\tmerit_points"
                          << "\tfact_key\tsector\topponent_country\tcausal_parent_index\n";
                for (const auto& m : p.merit_ledger) {
                    merit_out << m.round << '\t' << m.country << '\t' << m.commander_id << '\t'
                              << m.unit_identity << '\t' << merit_kind_name(m.kind) << '\t'
                              << m.target_tile << '\t' << m.merit_points << '\t'
                              << sanitize_tsv_field(m.fact_key) << '\t' << m.sector << '\t'
                              << m.opponent_country << '\t' << m.causal_parent_index << '\n';
                }
            }
            {
                std::ofstream honors_out;
                open(honors_out, "honors.tsv");
                honors_out << "round\tcountry\tcountry_name\tcommander_id\taward_id\ttitle\tprovenance"
                           << "\tsource_note\tfact_summary\tsource_merit_indices\n";
                for (const auto& h : p.national_honors) {
                    const std::string cname = p.countries.contains(h.country) ? p.countries.at(h.country).name : "";
                    std::string idx_str;
                    for (std::size_t i = 0; i < h.source_merit_indices.size(); ++i) {
                        if (i > 0) idx_str.push_back(',');
                        idx_str += std::to_string(h.source_merit_indices[i]);
                    }
                    if (idx_str.empty()) idx_str = "none";
                    honors_out << h.round_awarded << '\t' << h.country << '\t' << sanitize_tsv_field(cname) << '\t'
                               << h.commander_id << '\t' << sanitize_tsv_field(h.award_id) << '\t'
                               << sanitize_tsv_field(h.title) << '\t'
                               << (h.provenance == rules::HonorProvenance::historical ? "historical" : "game_original") << '\t'
                               << sanitize_tsv_field(h.source_note) << '\t'
                               << sanitize_tsv_field(h.fact_summary) << '\t' << idx_str << '\n';
                }
            }
            {
                std::ofstream dip_out;
                open(dip_out, "diplomacy-events.tsv");
                dip_out << "round\tactor_a\tactor_b\told_status\tnew_status\taid_money\taid_industry\treason\n";
                for (const auto& e : p.diplomatic_events) {
                    dip_out << e.round << '\t' << e.actor_a << '\t' << e.actor_b << '\t'
                            << rules::diplomatic_status_name(e.old_status) << '\t'
                            << rules::diplomatic_status_name(e.new_status) << '\t'
                            << e.aid_transferred.money << '\t' << e.aid_transferred.industry << '\t'
                            << sanitize_tsv_field(e.reason) << '\n';
                }
            }
            {
                std::ofstream lin_out;
                open(lin_out, "unit-lineage.tsv");
                lin_out << "unit_identity\tcountry\tarmy_type\tbattles_fought\tcities_captured\n";
                for (const auto& [uid, row] : unit_lineage_) {
                    lin_out << uid << '\t' << row.country << '\t' << row.army_type << '\t'
                            << row.battles_fought << '\t' << row.cities_captured << '\n';
                }
            }
        }
        std::ofstream file;
        open(file,"steps.txt");
        file << steps << '\n';
    }
    void failure(const std::string& reason) {
        std::ofstream file;
        open(file,"failure.txt");
        file << reason << '\n';
    }
private:
    struct UnitLineageRow {
        int country = -1;
        int army_type = -1;
        int battles_fought = 0;
        int cities_captured = 0;
        void observe(int battles, int captures) {
            battles_fought = std::max(battles_fought, battles);
            cities_captured = std::max(cities_captured, captures);
        }
    };
    void remember_unit(const rules::CombatTileSnapshot& tile, const rules::CombatDefinitions& defs) {
        if (!tile.unit || !tile.unit->identity || !tile.force_country()) return;
        auto& lin = unit_lineage_[tile.unit->identity];
        lin.country = *tile.force_country();
        lin.army_type = defs.armies.at(tile.unit->definition_index).type;
        lin.observe(tile.unit->battles_fought, tile.unit->cities_captured);
    }
    void open(std::ofstream& stream, const char* filename) {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(directory_/filename);
    }
    static long long percentile(std::vector<long long>& samples) {
        if (samples.empty()) return 0;
        auto it = samples.begin() + (samples.size()*95+99)/100-1;
        std::nth_element(samples.begin(),it,samples.end());
        return *it;
    }
    std::filesystem::path directory_;
    std::ofstream rows_, commands_, timing_, cities_, country_time_, isolated_, theater_, actors_;
    std::ofstream exchanges_;
    int timed_round_=-1, timed_country_=-1, first_step_=0;
    Clock::time_point country_start_;
    int seat_;
    std::string identity_;
    std::vector<int> city_tiles_, city_owner_, held_since_;
    std::map<int,int> gains_, losses_, created_, unit_count_;
    std::map<int,std::set<std::uint64_t>> prev_unit_ids_;
    std::map<std::uint64_t, UnitLineageRow> unit_lineage_;
    std::vector<long long> planning_, settlements_;
    Clock::time_point round_start_ = Clock::now();
};
} // namespace ew4::tools
