#include "field_sync.hpp"

#include <algorithm>

namespace serum {

FieldSyncModel::FieldSyncModel(std::string text, uint64_t revision)
    : text_(std::move(text)), revision_(revision), synced_text_(text_) {}

void FieldSyncModel::begin_composition() {
    composing_ = true;
}

std::optional<TextChange> FieldSyncModel::local_edit(const std::string& new_text) {
    text_ = new_text;
    if (composing_) return std::nullopt;
    if (new_text == synced_text_) return std::nullopt;
    uint64_t base = std::max(revision_, pending_core_revision_);
    revision_ = base + 1;
    pending_core_text_.reset();
    pending_core_revision_ = 0;
    synced_text_ = new_text;
    return TextChange{new_text, revision_};
}

CompositionEnd FieldSyncModel::end_composition(const std::optional<std::string>& final_text) {
    composing_ = false;
    if (final_text) {
        text_ = *final_text;
    } else if (pending_core_text_) {
        // Cancelled composition: fall back to the deferred core text.
        text_ = *pending_core_text_;
        revision_ = std::max(revision_, pending_core_revision_);
        synced_text_ = text_;
        pending_core_text_.reset();
        pending_core_revision_ = 0;
        CompositionEnd end;
        end.has_adopt = true;
        end.adopt_text = text_;
        return end;
    }
    if (text_ == synced_text_) {
        if (pending_core_text_) {
            text_ = *pending_core_text_;
            revision_ = std::max(revision_, pending_core_revision_);
            synced_text_ = text_;
            pending_core_text_.reset();
            pending_core_revision_ = 0;
            CompositionEnd end;
            end.has_adopt = true;
            end.adopt_text = text_;
            return end;
        }
        return CompositionEnd{};
    }
    uint64_t base = std::max(revision_, pending_core_revision_);
    revision_ = base + 1;
    pending_core_text_.reset();
    pending_core_revision_ = 0;
    synced_text_ = text_;
    CompositionEnd end;
    end.has_change = true;
    end.change = TextChange{text_, revision_};
    return end;
}

CoreTextApply FieldSyncModel::apply_core_text(const std::string& new_text, uint64_t core_revision) {
    if (core_revision <= revision_) return CoreTextApply::Ignored;
    if (composing_) {
        pending_core_text_ = new_text;
        pending_core_revision_ = core_revision;
        return CoreTextApply::Deferred;
    }
    text_ = new_text;
    revision_ = core_revision;
    synced_text_ = new_text;
    pending_core_text_.reset();
    pending_core_revision_ = 0;
    return CoreTextApply::Applied;
}

}  // namespace serum
