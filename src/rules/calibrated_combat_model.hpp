#pragma once

#include "algorithms/bayesian.hpp"

#include <array>
#include <cstddef>

namespace ew4::rules {

// Stanescu & Buro (AAAI AIIDE 2013) + MacKay (1992) Calibrated Bayesian Combat/Siege/Withdrawal Model.
// Zero external dependencies, zero heap allocations, deterministic IEEE-754 inference.
inline constexpr std::size_t kCombatFeatureCount = 26;
inline constexpr std::size_t kCombatDesignDim = kCombatFeatureCount + 1; // bias (index 0) + f00..f25
inline constexpr std::size_t kCombatPackedCholLen = (kCombatDesignDim * (kCombatDesignDim + 1)) / 2; // 378

enum CombatFeatureIndex : std::size_t {
    kFeatLogForceRatio = 0,       // f00 (legacy + smooth)
    kFeatLogTotalScale = 1,       // f01 (legacy)
    kFeatOwnArtillerySiege = 2,   // f02 (SCSA)
    kFeatOwnCavalryShare = 3,     // f03 (SCSA)
    kFeatFriendlyEntrench = 4,    // f04 (SCSA)
    kFeatEnemyArtilleryShare = 5, // f05 (SCSA)
    kFeatEnemyCavalryShare = 6,   // f06 (SCSA)
    kFeatCorridorChokepoint = 7,  // f07 (SCSA)
    kFeatStrategicDepth = 8,      // f08 (SCSA)
    kFeatFallbackWidth = 9,       // f09 (SCSA)
    kFeatApproachWidth = 10,      // f10 (SCSA)
    kFeatCoastalExposure = 11,    // f11 (SCSA)
    kFeatFlankExposure = 12,      // f12 (SCSA)
    kFeatTargetFortDefense = 13,  // f13 (legacy)
    kFeatCombinedArms = 14,       // f14 (SCSA)
    kFeatAvgHealthRatio = 15,     // f15 (SCSA)
    kFeatMarchHorizon = 16,       // f16 (SCSA)
    kFeatSubfrontSplit = 17,      // f17 (SCSA)
    kFeatSupplyHealth = 18,       // f18 (legacy)
    kFeatCommanderMod = 19,       // f19 (legacy)
    kFeatAlliedSupport = 20,      // f20 (legacy)
    kFeatMissionAdvance = 21,     // f21 (legacy + smooth)
    kFeatMissionDefend = 22,      // f22 (legacy + smooth)
    kFeatMissionWithdraw = 23,    // f23 (legacy + smooth)
    kFeatIsolationSupplyCut = 24, // f24 (SCSA)
    kFeatIntelConfidence = 25     // f25 (SCSA)
};

struct CombatFeatureVector {
    std::array<float, kCombatFeatureCount> x{};
    bool operator==(const CombatFeatureVector&) const = default;
};

struct FeatureStandardizer {
    static std::array<float, kCombatDesignDim> standardize(
        const CombatFeatureVector& fv,
        const std::array<float, kCombatFeatureCount>& mean,
        const std::array<float, kCombatFeatureCount>& stddev) noexcept;
};

// Exact row-major packed lower-triangular Cholesky quadratic form:
// ||L^T z||^2 = z^T (L L^T) z, matching tools/calibrate_combat_model.py verbatim.
double quadratic_form_chol(const std::array<float, kCombatPackedCholLen>& l_packed,
                           const std::array<float, kCombatDesignDim>& z) noexcept;

using algorithms::LogisticPrediction;
using algorithms::RidgePrediction;
using BayesianLogisticHead = algorithms::BayesianLogisticHead<kCombatDesignDim>;
using BayesianRidgeHead = algorithms::BayesianRidgeHead<kCombatDesignDim>;
static_assert(kCombatPackedCholLen == algorithms::packed_size<kCombatDesignDim>);

struct CalibratedCombatPrediction {
    float p_siege_capture = 0.5f;
    float siege_logit_std = 0.0f;
    float siege_epistemic_prob_std = 0.0f;

    float p_front_hold = 0.5f;
    float hold_logit_std = 0.0f;
    float hold_epistemic_prob_std = 0.0f;

    float friendly_attrition_mean = 0.15f;
    float friendly_attrition_epistemic_std = 0.05f;
    float friendly_attrition_total_std = 0.10f;

    float enemy_attrition_mean = 0.15f;
    float enemy_attrition_epistemic_std = 0.05f;
    float enemy_attrition_total_std = 0.10f;

    float withdrawal_survival_mean = 0.70f;
    float withdrawal_survival_epistemic_std = 0.05f;
    float withdrawal_survival_total_std = 0.10f;

    // Scalar posterior epistemic uncertainty summary for risk-averse COA scoring.
    float combined_epistemic_sigma() const noexcept;
};

// Separate result types keep unsampled fields out of reach. The full
// five-head result remains available for calibration and diagnostics.
struct SubfrontPrediction {
    float p_siege_capture;
    float p_front_hold;
    float friendly_attrition_mean;
    float enemy_attrition_mean;
    float predictive_sigma;
};

struct UrgencyPrediction {
    float p_siege_capture;
    float friendly_attrition_mean;
};

struct CalibratedCombatModel {
    int schema_version = 1;
    std::array<float, kCombatFeatureCount> feature_mean{};
    std::array<float, kCombatFeatureCount> feature_std{};
    BayesianLogisticHead siege_capture{};
    BayesianLogisticHead front_hold{};
    BayesianRidgeHead friendly_attrition{};
    BayesianRidgeHead enemy_attrition{};
    BayesianRidgeHead withdrawal_survival{};

    SubfrontPrediction predict_subfront(const CombatFeatureVector& fv) const noexcept;
    UrgencyPrediction predict_urgency(const CombatFeatureVector& fv) const noexcept;
    RidgePrediction predict_withdrawal(const CombatFeatureVector& fv) const noexcept;
    CalibratedCombatPrediction predict_all(const CombatFeatureVector& fv) const noexcept;
};

void populate_default_calibrated_combat_model(CalibratedCombatModel& model) noexcept;
const CalibratedCombatModel& default_calibrated_combat_model() noexcept;

} // namespace ew4::rules
