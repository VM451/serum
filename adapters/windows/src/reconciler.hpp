#pragma once

#include "protocol.hpp"

#include <map>
#include <string>
#include <vector>

namespace serum {

struct ReconcileUpdate {
    bool accepted = false;
    bool stale = false;
    std::vector<std::string> added;
    std::vector<std::string> removed;
    std::vector<std::string> type_replaced;
    std::vector<std::string> updated;
};

/// Matches nodes by ID and type between frames; drops stale sequences; a type
/// change is reported so the host replaces the control.
class Reconciler {
  public:
    ReconcileUpdate apply(const Frame& frame);
    void reset();
    uint64_t last_sequence() const { return last_sequence_; }
    size_t node_count() const { return nodes_.size(); }

  private:
    uint64_t last_sequence_ = 0;
    std::map<std::string, Node> nodes_;
};

}  // namespace serum
