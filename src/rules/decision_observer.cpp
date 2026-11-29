#include "rules/decision_observer.hpp"

namespace ew4::rules {
thread_local DecisionObserver* decision_observer = nullptr;
}
