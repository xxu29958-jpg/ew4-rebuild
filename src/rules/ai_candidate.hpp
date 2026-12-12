#pragma once

namespace ew4::rules {

// Selection belongs to one enhanced decision. Nested planning and exception
// exits restore the caller without mutating a shared catalog or a save.
class CandidateDecision {
  public:
#ifdef EW4_1805_CANDIDATE
    static constexpr bool built = true;
#else
    static constexpr bool built = false;
#endif
    CandidateDecision(int country, bool eligible) noexcept : previous_(current_) {
        current_ = built && eligible ? country : -1;
    }
    ~CandidateDecision() { current_ = previous_; }
    CandidateDecision(const CandidateDecision&) = delete;
    CandidateDecision& operator=(const CandidateDecision&) = delete;

    static bool active(int country) noexcept { return built && country >= 0 && current_ == country; }

  private:
    inline static thread_local int current_ = -1;
    int previous_;
};
} // namespace ew4::rules
