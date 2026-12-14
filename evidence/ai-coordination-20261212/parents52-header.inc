// Apply to directive44.cpp at the start of the file. The per-decision
// counter is set immediately before the normal advance call.
#include "rules/decision_observer.hpp"
#include <iostream>
int tick52=0;
static void trace52(int seat, std::string_view name, std::int64_t n) {
    if (name=="g_field" || name.starts_with("u_"))
        std::clog<<"op\t"<<tick52<<'\t'<<seat<<'\t'<<name<<'\t'<<n<<'\n';
}
