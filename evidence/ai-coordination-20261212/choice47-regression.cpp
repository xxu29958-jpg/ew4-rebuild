#define main ew4_prior_oep_main
#include "oep_tactics_test.cpp"
#undef main
int main() try {
    test_movement_without_a_strike(make_defs());
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
