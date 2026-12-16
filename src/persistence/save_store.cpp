#include "persistence/save_store.hpp"

#include <cerrno>
#include <fstream>
#include <limits>
#include <system_error>
#include <type_traits>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace ew4::persistence {
namespace {
namespace fs = std::filesystem;
constexpr const char *slots[] = {"slot-a.ew4save", "slot-b.ew4save"};

[[noreturn]] void io_error(const char *operation, SaveErrorKind kind = SaveErrorKind::io) {
#ifdef _WIN32
    const std::error_code error(static_cast<int>(GetLastError()), std::system_category());
#else
    const std::error_code error(errno, std::generic_category());
#endif
    throw SaveError(kind, std::string(operation) + ": " + error.message());
}

class SlotLock {
  public:
    explicit SlotLock(const fs::path &directory) {
        if (!fs::is_directory(directory))
            throw SaveError(SaveErrorKind::io, "Save slot directory does not exist");
        const auto path = directory / "slot.lock";
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            io_error("Open save lock", error == ERROR_SHARING_VIOLATION ? SaveErrorKind::busy : SaveErrorKind::io);
        }
#else
        handle_ = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (handle_ < 0)
            io_error("Open save lock");
        if (flock(handle_, LOCK_EX | LOCK_NB) != 0) {
            const int error = errno;
            close(handle_);
            errno = error;
            io_error("Acquire save lock", error == EWOULDBLOCK ? SaveErrorKind::busy : SaveErrorKind::io);
        }
#endif
    }
    SlotLock(const SlotLock &) = delete;
    SlotLock &operator=(const SlotLock &) = delete;
    ~SlotLock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        close(handle_);
#endif
    }

  private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int handle_ = -1;
#endif
};

template <class State> struct InspectedSlot {
    bool present = false;
    std::optional<SavedSnapshot<State>> saved;
    std::string error;
    std::vector<std::byte> bytes;
};

template <class State>
InspectedSlot<State> inspect(const fs::path &path, std::string_view content_id,
                             const rules::CombatDefinitions &definitions, std::string_view profile_content_id) {
    if (!fs::exists(path))
        return {};
    InspectedSlot<State> result;
    result.present = true;
    if (!fs::is_regular_file(path))
        throw SaveError(SaveErrorKind::io, "Save slot path is not a regular file");
    const auto size = fs::file_size(path);
    if (size > maximum_save_bytes) {
        result.error = "Save file exceeds size limit";
        return result;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw SaveError(SaveErrorKind::io, "Cannot open save slot for reading");
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input || input.peek() != std::char_traits<char>::eof())
        throw SaveError(SaveErrorKind::io, "Save slot could not be read completely");
    try {
        if constexpr (std::is_same_v<State, runtime::GameState>)
            result.saved = decode_game_save(bytes, content_id, definitions);
        else
            result.saved = decode_career_save(bytes, content_id, profile_content_id, definitions);
        result.bytes = std::move(bytes);
    } catch (const SaveError &error) {
        // Unknown versions/content must not be rolled back or overwritten by
        // an older build merely because the other slot is still readable.
        if (error.kind != SaveErrorKind::corrupt)
            throw;
        result.error = error.what();
    }
    return result;
}

template <class State> struct Inspection {
    std::array<InspectedSlot<State>, 2> slots;
    int latest = -1;
};
template <class State>
Inspection<State> inspect_store(const fs::path &directory, std::string_view content_id,
                                const rules::CombatDefinitions &definitions, std::string_view profile_content_id) {
    Inspection<State> result{{inspect<State>(directory / slots[0], content_id, definitions, profile_content_id),
                              inspect<State>(directory / slots[1], content_id, definitions, profile_content_id)}};
    for (int i = 0; i < 2; ++i) {
        const auto &candidate = result.slots[i].saved;
        if (!candidate)
            continue;
        if (result.latest < 0 || candidate->generation > result.slots[result.latest].saved->generation)
            result.latest = i;
    }
    if (result.slots[0].saved && result.slots[1].saved &&
        result.slots[0].saved->generation == result.slots[1].saved->generation &&
        result.slots[0].saved->state != result.slots[1].saved->state)
        throw SaveError(SaveErrorKind::corrupt, "Conflicting save snapshots have the same generation");
    if (result.latest < 0 && (result.slots[0].present || result.slots[1].present))
        throw SaveError(SaveErrorKind::corrupt, "Both save snapshots are unusable; preserved for recovery");
    return result;
}

void write_pending(const fs::path &path, std::span<const std::byte> bytes, const SaveObserver &observer) {
#ifdef _WIN32
    HANDLE file =
        CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        io_error("Create pending save");
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            DWORD written = 0;
            if (!WriteFile(file, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset), &written,
                           nullptr) ||
                written == 0)
                io_error("Write pending save");
            offset += written;
        }
        if (observer)
            observer(SaveStage::pending_written);
        if (!FlushFileBuffers(file))
            io_error("Flush pending save");
        if (observer)
            observer(SaveStage::pending_flushed);
    } catch (...) {
        CloseHandle(file);
        throw;
    }
    if (!CloseHandle(file))
        io_error("Close pending save");
#else
    const int file = open(path.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0)
        io_error("Create pending save");
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto written = write(file, bytes.data() + offset, bytes.size() - offset);
            if (written < 0 && errno == EINTR)
                continue;
            if (written <= 0)
                io_error("Write pending save");
            offset += static_cast<std::size_t>(written);
        }
        if (observer)
            observer(SaveStage::pending_written);
        if (fsync(file) != 0)
            io_error("Flush pending save");
        if (observer)
            observer(SaveStage::pending_flushed);
    } catch (...) {
        close(file);
        throw;
    }
    if (close(file) != 0)
        io_error("Close pending save");
#endif
}

void publish(const fs::path &pending, const fs::path &target, const fs::path &directory) {
#ifdef _WIN32
    (void)directory;
    if (!MoveFileExW(pending.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        io_error("Publish save; reload to resolve commit state", SaveErrorKind::commit_uncertain);
#else
    if (rename(pending.c_str(), target.c_str()) != 0)
        io_error("Publish save");
    const int parent = open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (parent < 0)
        io_error("Open save directory after commit", SaveErrorKind::commit_uncertain);
    const int result = fsync(parent);
    const int error = errno;
    close(parent);
    if (result != 0) {
        errno = error;
        io_error("Flush committed save directory", SaveErrorKind::commit_uncertain);
    }
#endif
}
template <class State>
LoadedSnapshot<State> load_snapshot(const fs::path &directory, std::string_view content_id,
                                    const rules::CombatDefinitions &definitions,
                                    std::string_view profile_content_id) {
    const SlotLock lock(directory);
    auto scan = inspect_store<State>(directory, content_id, definitions, profile_content_id);
    LoadedSnapshot<State> result{};
    if (scan.latest >= 0) {
        result.saved = std::move(scan.slots[scan.latest].saved);
        result.modified = fs::last_write_time(directory / slots[scan.latest]);
    }
    result.interrupted_write_present = fs::exists(directory / "slot.pending");
    for (int i = 0; i < 2; ++i)
        if (!scan.slots[i].error.empty()) {
            result.recovered_from_corruption = true;
            result.diagnostics.push_back(std::string(slots[i]) + ": " + scan.slots[i].error);
        }
    return result;
}

template <class State>
std::uint64_t save_snapshot(const fs::path &directory, const State &state,
                            const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                            const SaveObserver &observer, const std::optional<BattleViewport> &viewport) {
    const SlotLock lock(directory);
    std::string profile_content_id;
    if constexpr (std::is_same_v<State, runtime::CareerState>)
        profile_content_id = state.profile_content_id;
    const auto scan = inspect_store<State>(directory, state.content_id, definitions, profile_content_id);
    const auto generation = scan.latest < 0 ? 0 : scan.slots[scan.latest].saved->generation;
    if (generation != expected_generation)
        throw SaveError(SaveErrorKind::conflict, "Save was changed since this session loaded it");
    if (generation == std::numeric_limits<std::uint64_t>::max())
        throw SaveError(SaveErrorKind::invalid_state, "Save generations exhausted");
    const auto bytes = [&] {
        if constexpr (std::is_same_v<State, runtime::GameState>)
            return encode_game_save(state, generation + 1, definitions, viewport);
        else
            return encode_career_save(state, generation + 1, definitions, viewport);
    }();
    // Preserve each old-format generation before rotating either live slot.
    // A retry checks the immutable copy; it never overwrites conflicting backup evidence.
    for (const auto &old : scan.slots) {
        if (!old.saved || old.saved->format_version >=
                              (std::is_same_v<State, runtime::CareerState> ? current_career_format : current_game_format))
            continue;
        const auto name = "format-v" + std::to_string(old.saved->format_version) + "-generation-" +
                          std::to_string(old.saved->generation) + ".ew4save";
        const auto backup = directory / name;
        const auto existing = inspect<State>(backup, state.content_id, definitions, profile_content_id);
        if (existing.present) {
            if (!existing.saved || existing.bytes != old.bytes)
                throw SaveError(SaveErrorKind::io, "Old-format backup differs; migration stopped");
        } else {
            const auto staging = directory / (name + ".pending");
            write_pending(staging, old.bytes, {});
            publish(staging, backup, directory);
            const auto verified = inspect<State>(backup, state.content_id, definitions, profile_content_id);
            if (!verified.saved || verified.bytes != old.bytes)
                throw SaveError(SaveErrorKind::io, "Old-format backup could not be verified");
        }
    }
    const auto pending = directory / "slot.pending";
    write_pending(pending, bytes, observer);
    const int destination = scan.latest == 0 ? 1 : 0;
    publish(pending, directory / slots[destination], directory);
    if (observer) {
        try {
            observer(SaveStage::committed);
        } catch (...) {
            throw SaveError(SaveErrorKind::commit_uncertain,
                            "Save committed but completion notification failed; reload before retry");
        }
    }
    return generation + 1;
}
} // namespace
LoadedGame load_game(const fs::path &directory, std::string_view content_id,
                     const rules::CombatDefinitions &definitions) {
    return load_snapshot<runtime::GameState>(directory, content_id, definitions, {});
}
std::uint64_t save_game(const fs::path &directory, const runtime::GameState &state,
                        const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                        const SaveObserver &observer, const std::optional<BattleViewport> &viewport) {
    return save_snapshot(directory, state, definitions, expected_generation, observer, viewport);
}
LoadedCareer load_career(const fs::path &directory, std::string_view content_id,
                         std::string_view profile_content_id, const rules::CombatDefinitions &definitions) {
    return load_snapshot<runtime::CareerState>(directory, content_id, definitions, profile_content_id);
}
std::uint64_t save_career(const fs::path &directory, const runtime::CareerState &state,
                          const rules::CombatDefinitions &definitions, std::uint64_t expected_generation,
                          const SaveObserver &observer, const std::optional<BattleViewport> &viewport) {
    return save_snapshot(directory, state, definitions, expected_generation, observer, viewport);
}
} // namespace ew4::persistence
