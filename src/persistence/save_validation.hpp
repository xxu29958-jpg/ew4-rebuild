#pragma once
#include "persistence/game_save.hpp"

namespace ew4::persistence {
inline void require_save_state(bool condition, const char *message) {
    if (!condition)
        throw SaveError(SaveErrorKind::invalid_state, message);
}
} // namespace ew4::persistence
