// Read rows of 26 IEEE float32 features. Emit the design, all heads and combined uncertainty.
#include "rules/calibrated_combat_model.hpp"
#include <array>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    using namespace ew4::rules;
    if (argc != 3) return 2;
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) return 3;
    int count = 0;
    const auto& model = default_calibrated_combat_model();
    CombatFeatureVector f;
    while (input.read(reinterpret_cast<char*>(f.x.data()), sizeof(f.x))) {
        const auto z = FeatureStandardizer::standardize(f, model.feature_mean, model.feature_std);
        const auto p = model.predict_all(f);
        const std::array<float, 16> heads{
            p.p_siege_capture, p.siege_logit_std, p.siege_epistemic_prob_std,
            p.p_front_hold, p.hold_logit_std, p.hold_epistemic_prob_std,
            p.friendly_attrition_mean, p.friendly_attrition_epistemic_std, p.friendly_attrition_total_std,
            p.enemy_attrition_mean, p.enemy_attrition_epistemic_std, p.enemy_attrition_total_std,
            p.withdrawal_survival_mean, p.withdrawal_survival_epistemic_std, p.withdrawal_survival_total_std,
            p.combined_epistemic_sigma()};
        output.write(reinterpret_cast<const char*>(z.data()), sizeof(z));
        output.write(reinterpret_cast<const char*>(heads.data()), sizeof(heads));
        ++count;
    }
    output.close();
    std::cout << count << " by " << (kCombatDesignDim + 16) << " floats\n";
    return count > 0 && input.eof() && input.gcount() == 0 && output ? 0 : 4;
}
