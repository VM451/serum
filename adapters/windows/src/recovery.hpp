#pragma once

#include "protocol.hpp"

#include <optional>

namespace serum {

struct RecoveryPlan {
    enum class Action { Restore, StartClean };
    Action action = Action::Restore;
    std::optional<Bytes> snapshot;

    static RecoveryPlan restore(std::optional<Bytes> snapshot) { return RecoveryPlan{Action::Restore, std::move(snapshot)}; }
    static RecoveryPlan start_clean(std::optional<Bytes> bad) { return RecoveryPlan{Action::StartClean, std::move(bad)}; }
    bool operator==(const RecoveryPlan& other) const { return action == other.action && snapshot == other.snapshot; }
};

/// Core trap -> restore last snapshot; trap again on restore -> start clean
/// and keep the bad snapshot; a healthy dispatch resets the retry counter.
class RecoveryPolicy {
  public:
    explicit RecoveryPolicy(std::optional<Bytes> last_good = std::nullopt)
        : last_good_(std::move(last_good)) {}

    void note_healthy(const std::optional<Bytes>& snapshot) {
        if (snapshot) last_good_ = snapshot;
        restore_attempted_ = false;
    }

    RecoveryPlan note_trap() {
        ++traps_seen_;
        if (restore_attempted_) {
            bad_snapshot_ = last_good_;
            last_good_.reset();
            restore_attempted_ = false;
            return RecoveryPlan::start_clean(bad_snapshot_);
        }
        restore_attempted_ = true;
        return RecoveryPlan::restore(last_good_);
    }

    RecoveryPlan note_restore_failed() {
        bad_snapshot_ = last_good_;
        last_good_.reset();
        restore_attempted_ = false;
        return RecoveryPlan::start_clean(bad_snapshot_);
    }

    const std::optional<Bytes>& last_good_snapshot() const { return last_good_; }
    const std::optional<Bytes>& bad_snapshot() const { return bad_snapshot_; }
    bool restore_attempted() const { return restore_attempted_; }
    int traps_seen() const { return traps_seen_; }

  private:
    std::optional<Bytes> last_good_;
    std::optional<Bytes> bad_snapshot_;
    bool restore_attempted_ = false;
    int traps_seen_ = 0;
};

}  // namespace serum
