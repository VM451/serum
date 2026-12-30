#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace serum {

struct TextChange {
    std::string text;
    uint64_t revision = 0;
    bool operator==(const TextChange& other) const { return text == other.text && revision == other.revision; }
};

struct CompositionEnd {
    bool has_adopt = false;
    std::string adopt_text;
    bool has_change = false;
    TextChange change;
};

enum class CoreTextApply { Ignored, Applied, Deferred };

/// Host-owned text field state (PRD 8.1): revisions, stale-echo rejection, and
/// never replacing text during IME composition.
class FieldSyncModel {
  public:
    FieldSyncModel(std::string text = "", uint64_t revision = 0);

    const std::string& text() const { return text_; }
    uint64_t revision() const { return revision_; }
    bool composing() const { return composing_; }
    bool has_unsynced_text() const { return text_ != synced_text_; }

    void begin_composition();
    std::optional<TextChange> local_edit(const std::string& new_text);
    CompositionEnd end_composition(const std::optional<std::string>& final_text);
    CoreTextApply apply_core_text(const std::string& new_text, uint64_t core_revision);

  private:
    std::string text_;
    uint64_t revision_ = 0;
    bool composing_ = false;
    std::string synced_text_;
    std::optional<std::string> pending_core_text_;
    uint64_t pending_core_revision_ = 0;
};

}  // namespace serum
