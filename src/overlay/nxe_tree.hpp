#pragma once
#include "nxe_model.hpp"

namespace nxe {
struct Row {
    enum Kind { Object, Loading, Empty, Error, Pager, Limit } kind = Object;
    Node node;
    string key, path;
    int depth = 0;
    bool open = false, cycle = false;
};
// Flat copies keep all row references valid across button callbacks. Filtering
// walks cached, collapsed descendants without changing the original open paths.
struct Tree {
    std::vector<Row> rows;
    string filter;
    int scope = 0, budget = 0;
    std::unordered_set<string> ancestors;
    void visit(const Model& m, const Node& n, const string& parentKey, const string& parentPath,
               int index, int depth) {
        if (--budget < 0) return;
        size_t at = rows.size();
        // Siblings are unique by oid. Positions change when a node is inserted.
        string key = parentKey + "/" + (n.oid.empty() ? "#" + std::to_string(index) : n.oid);
        string path = parentPath.empty() ? n.label : parentPath + " / " + n.label;
        bool cycle = ancestors.count(n.oid) != 0;
        bool opened = m.opened.count(key) != 0 && !cycle;
        rows.push_back({Row::Object,n,key,path,depth,opened,cycle});
        auto it = m.branches.find(n.oid);
        if (!cycle && (opened || !filter.empty()) && it != m.branches.end()) {
            const auto& b = it->second;
            auto note = [&](Row::Kind kind, const string& label){
                Node message;
                message.oid = n.oid; message.label = label;
                rows.push_back({kind,message,key + "#note",path,depth+1});
            };
            if (depth >= 48) {
                if (opened) note(Row::Limit,"Depth limit reached");
            } else if (b.pending) {
                if (opened) note(Row::Loading,"Loading...");
            } else if (!b.error.empty()) {
                if (opened) note(Row::Error,b.error);
            } else if (b.loaded) {
                if (opened && b.rows.empty()) note(Row::Empty, "No children");
                if (opened && (b.page.offset || b.page.more())) note(Row::Pager, "");
                ancestors.insert(n.oid);
                int i = b.page.offset;
                for (const auto& child : b.rows) {
                    if (budget <= 0) break;
                    visit(m, child, key, path, i++, depth+1);
                }
                ancestors.erase(n.oid);
            }
        }
        if (!filter.empty()) {
            // A status/pager line by itself is not a search match.
            bool hasMatch = rows.size() > at + 1 && rows[at+1].kind == Row::Object;
            if (rows.size() > at + 2) hasMatch = true;
            if (hasMatch) rows[at].open = true;
            else if (!contains(n.label,filter) && !contains(n.type,filter)) rows.resize(at);
        }
    }
    void sync(Model& m, double now) const {
        if (!m.live || now < m.nextSync || m.syncId || m.rootsId || m.inspectId ||
            !m.rootError.empty() || m.pending.size() >= 8) return;
        m.nextSync = now + .5;
        Json requests = Json::array();
        size_t scanned = 0;
        while (scanned < rows.size() && requests.size() < 2) {
            m.syncCursor %= rows.size();
            const auto& row = rows[m.syncCursor++];
            ++scanned;
            if (row.kind != Row::Object || row.cycle || !row.open || !m.opened.count(row.key)) continue;
            const auto b = m.branches.find(row.node.oid);
            if (b == m.branches.end() || b->second.pending || b->second.manualOnly || !b->second.loaded) continue;
            requests.push_back({{"oid",row.node.oid},{"offset",b->second.page.offset}});
        }
        m.syncId = m.post("sync", {{"branches",requests},{"selected",m.selected.oid}});
        if (!m.syncId) m.live = false;
    }
    void rebuild(Model& m, int rootScope, const string& query) {
        if (!m.dirty && query == filter && scope == rootScope) return;
        scope = rootScope; filter = query; m.dirty = false;
        rows.clear(); budget = 20000;
        const char* prefixes[] = {"","[UI]","[3D]","[Core]"};
        int i = 0;
        for (const auto& n : m.roots) {
            if (n.label.find(prefixes[scope]) == 0) visit(m,n,"","",i,0);
            ++i;
        }
        if (!m.selected.key.empty()) {
            for (const auto& row : rows) {
                if (row.kind == Row::Object && row.key == m.selected.key) {
                    m.selected.label = row.node.label;
                    m.selected.path = row.path;
                    break;
                }
            }
        }
        if (budget <= 0) {
            Row warning; warning.kind = Row::Limit; warning.key = "limit";
            warning.node.label = "View limit reached. Collapse some branches.";
            rows.push_back(warning);
        }
    }
};
} // namespace nxe
