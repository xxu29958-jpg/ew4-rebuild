#include "../../tests/tactical_sight_fixture.hpp"
#include <iostream>

int main() try {
    for (int w : {25, 65, 100, 120}) {
        for (bool wrap : {false, true}) {
            for (int partner : {8, 12, 24, 28}) {
                for (bool first : {false, true}) {
                    for (bool ally : {first, !first, !first, first}) {
                        const auto r = sight_regression::sample(w,w==25?14:66,partner,first?274:273,ally,wrap);
                        std::cout<<w<<' '<<wrap<<' '<<partner<<' '<<first<<' '<<ally<<' '<<r.signature
                            <<' '<<r.extra<<' '<<r.missing<<' '<<r.changed_power<<' '<<r.belief
                            <<' '<<r.wrong_belief<<' '<<r.leaked_contact<<'\n';
                    }
                }
            }
        }
    }
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
