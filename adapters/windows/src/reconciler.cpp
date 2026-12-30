#include "reconciler.hpp"

#include <algorithm>

namespace serum {

ReconcileUpdate Reconciler::apply(const Frame& frame) {
    if (frame.sequence <= last_sequence_) {
        ReconcileUpdate stale;
        stale.stale = true;
        return stale;
    }
    std::map<std::string, Node> incoming;
    std::vector<std::string> order;
    struct Walker {
        std::map<std::string, Node>& incoming;
        std::vector<std::string>& order;
        void walk(const Node& n) {
            incoming[n.id] = n;
            order.push_back(n.id);
            for (const auto& c : n.children) walk(c);
        }
    };
    Walker w{incoming, order};
    w.walk(frame.root);

    ReconcileUpdate update;
    update.accepted = true;
    for (const auto& id : order) {
        const Node& fresh = incoming[id];
        auto it = nodes_.find(id);
        if (it == nodes_.end()) {
            update.added.push_back(id);
            continue;
        }
        const Node& old = it->second;
        if (old.kind != fresh.kind) {
            update.type_replaced.push_back(id);
            continue;
        }
        bool changed = old.props != fresh.props || old.events != fresh.events;
        if (!changed) {
            if (old.children.size() != fresh.children.size()) {
                changed = true;
            } else {
                for (size_t i = 0; i < old.children.size(); ++i) {
                    if (old.children[i].id != fresh.children[i].id) { changed = true; break; }
                }
            }
        }
        if (changed) update.updated.push_back(id);
    }
    for (const auto& kv : nodes_) {
        if (!incoming.count(kv.first)) update.removed.push_back(kv.first);
    }
    std::sort(update.removed.begin(), update.removed.end());
    nodes_ = std::move(incoming);
    last_sequence_ = frame.sequence;
    return update;
}

void Reconciler::reset() {
    last_sequence_ = 0;
    nodes_.clear();
}

}  // namespace serum
