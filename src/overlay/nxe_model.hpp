#pragma once
#include "json.hpp"
#include "nxe_console.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <deque>
#include <functional>
#include <set>
#include <stdexcept>
#include <utility>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nxe {
using Json = nlohmann::json;
using std::string;
using Clock = std::chrono::steady_clock;

inline bool contains(const string& text, const string& part) {
    return part.empty() || std::search(text.begin(), text.end(), part.begin(), part.end(),
        [](unsigned char a, unsigned char b){ return std::tolower(a) == std::tolower(b); }) != text.end();
}

inline string field(const Json& data, const char* key) {
    auto it = data.find(key);
    return it != data.end() && it->is_string() ? it->get<string>() : string();
}

struct LogLine { uint64_t id, group; int level; string text; };
struct Log {
    static constexpr size_t capacity = 2000;
    static constexpr size_t byteLimit = 4 * 1024 * 1024;
    std::deque<LogLine> lines;
    std::set<uint64_t> selected;
    uint64_t next = 1, anchor = 0;
    size_t bytes = 0;
    bool follow = true, jump = false;
    string filter;
    int level = -1;
    bool newestFirst = true;

    void clearSelection() { selected.clear(); anchor = 0; }
    void clear() { lines.clear(); bytes = 0; clearSelection(); jump = true; }
    void append(int severity, const string& text) {
        const auto group = next;
        size_t pos = 0;
        do {
            size_t end = text.find_first_of("\r\n", pos);
            if (end == string::npos) end = text.size();
            string value = text.substr(pos, end - pos);
            if (value.size() > byteLimit) {
                size_t cut = byteLimit - 3;
                while ((value[cut] & 0xc0) == 0x80) --cut;
                value.resize(cut);
                value += "...";
            }
            bytes += value.size();
            lines.push_back({next++, group, severity, std::move(value)});
            while (lines.size() > capacity || bytes > byteLimit) {
                if (anchor == lines.front().id) anchor = 0;
                selected.erase(lines.front().id);
                bytes -= lines.front().text.size();
                lines.pop_front();
            }
            if (end == text.size()) break;
            pos = end + 1;
            if (text[end] == '\r' && pos < text.size() && text[pos] == '\n') ++pos;
        } while (pos < text.size());
        jump = follow;
    }
    using Rows = std::vector<const LogLine*>;
    Rows visible() const {
        Rows rows;
        for (const auto& line : lines)
            if ((level < 0 || line.level == level) && contains(line.text, filter)) rows.push_back(&line);
        if (newestFirst) {
            // Reverse messages, keeping each message's original line order.
            std::reverse(rows.begin(), rows.end());
            for (auto begin = rows.begin(); begin != rows.end();) {
                auto end = begin + 1;
                while (end != rows.end() && (*end)->group == (*begin)->group) ++end;
                std::reverse(begin,end);
                begin = end;
            }
        }
        return rows;
    }
    void selectAll(const Rows& rows) {
        clearSelection();
        for (auto line : rows) selected.insert(line->id);
        if (!rows.empty()) anchor = rows.front()->id;
    }
    void click(uint64_t id, bool ctrl, bool shift, const Rows& rows) {
        auto it = std::find_if(rows.begin(), rows.end(), [this](const LogLine* l){return l->id == anchor;});
        if (shift && it != rows.end()) {
            if (!ctrl) selected.clear();
            auto last = std::find_if(rows.begin(),rows.end(),[id](const LogLine* l){return l->id == id;});
            if (last == rows.end()) return;
            if (last < it) std::swap(it, last);
            for (; it <= last; ++it) selected.insert((*it)->id);
        } else {
            if (!ctrl) selected.clear();
            if (!selected.erase(id)) selected.insert(id);
            anchor = id;
        }
    }
    // Clipboard order is always chronological, including multi-line tracebacks.
    string copy(bool all = false) const {
        string out;
        bool first = true;
        for (const auto& l : lines) {
            if (level >= 0 && l.level != level) continue;
            if (!contains(l.text, filter) || (!all && !selected.count(l.id))) continue;
            if (!first) out += "\n";
            out += l.text;
            first = false;
        }
        return out;
    }
};

struct Node {
    string oid, label, type, path, value;
    bool expandable = false, canHide = false, visible = true, collection = false;
    int count = -1;
    static Node parse(const Json& obj) {
        Node n;
        n.oid = field(obj, "oid");
        n.label = field(obj, "label");
        n.type = field(obj, "type");
        n.path = field(obj, "path");
        n.value = field(obj, "value");
        n.canHide = obj.value("has_vis", false);
        n.visible = obj.value("vis", true);
        n.count = obj.value("child_count", -1);
        n.collection = obj.value("collection", false);
        n.expandable = !n.oid.empty() && (obj.value("has_children", false) || n.count > 0);
        return n;
    }
};
inline std::vector<Node> nodes(const Json& items) {
    if (!items.is_array()) throw std::runtime_error("Expected an array of nodes");
    std::vector<Node> out;
    for (const auto& i : items) out.push_back(Node::parse(i));
    return out;
}
struct Page {
    int offset = 0, total = 0, size = 100;
    bool more() const { return total > offset + size; }
    void read(const Json& data, int count) {
        offset = data.value("offset", 0);
        total = data.value("total", count);
        size = data.value("page_size", 100);
        if (size < 1 || offset < 0 || total < 0) throw std::runtime_error("Invalid page");
    }
};
struct Branch {
    std::vector<Node> rows;
    int pending = 0;
    bool loaded = false;
    Page page;
    string error;
    bool manualOnly = false;
};
struct Selection {
    string oid, label, path, key;
    int offset = 0;
    string scalar = {};
    bool valid() const { return !oid.empty() || !scalar.empty(); }
};
struct Pending {
    string action, oid;
    Clock::time_point sent;
    int tab = 0;
    unsigned generation = 0, epoch = 0;
    string source = {};
};

struct Model {
    // All mutable view state is owned by the UI thread.
    std::function<bool(int,const string&,const Json&)> send;
    std::unordered_map<int,Pending> pending;
    int nextId = 0, rootsId = 0, inspectId = 0, searchId = 0;
    int syncId = 0;
    bool live = true;
    double nextSync = 0;
    size_t syncCursor = 0;
    unsigned revision = 0;
    std::vector<Node> roots, results;
    std::unordered_map<string, Branch> branches;
    std::unordered_set<string> opened; // paths, never object IDs
    std::deque<Selection> back, forward;
    Selection selected;
    Json details;
    Page page;
    string inspectError, rootError, searchError, lastResult;
    int resultRequest = 0;
    bool methodResult = false;
    Console console;
    Log log;
    bool dirty = true, showInspector = true, resetInspector = false;
    int post(const string& action, const Json& payload) {
        int id = ++nextId;
        try {
            if (send && send(id, action, payload)) {
                pending.emplace(id, Pending{action, field(payload,"oid"), Clock::now()});
                pending.at(id).epoch=console.epoch;
                return id;
            }
        } catch (const std::exception& e) { log.append(2, e.what()); }
        log.append(2, "Unable to submit " + action + ". Is the data source ready?");
        return 0;
    }
    bool runScript() {
        auto& tab = console.active();
        string cmd=tab.code.data();
        if(cmd.find_first_not_of(" \t\n\r")==string::npos) return false;
        int id = post("eval",{{"code",cmd},{"guard",console.guard}});
        if(!id) return false;
        tab.remember(cmd);
        auto& req=pending.at(id);
        req.tab=tab.id; req.generation=tab.generation;
        req.source=cmd.substr(0,cmd.find('\n'));
        return true;
    }
    void recordOutput(int id,const Pending& r,const Json& data,bool error=false) {
        auto* tab=console.find(r.tab);
        if(!tab || tab->generation!=r.generation) return;
        CommandOutput out;
        out.id=id; out.epoch=r.epoch; out.error=error; out.source=r.source;
        out.text=field(data,"output"); out.printed=field(data,"stdout");
        if(data.contains("tree") && data["tree"].is_object()) out.tree=data["tree"];
        tab->append(std::move(out));
    }
    void sampleWatch(double now,bool once=false) {
        auto& w=console.watch;
        if(rootsId || w.pending || w.paths.empty() || (!once && (w.paused || now<w.due || !w.visible))) return;
        const double delay[]={0.25,0.5,1.0,2.0};
        w.due=now+delay[w.interval];
        w.pending=post("watch",{{"paths",w.paths}});
        if(!w.pending) { w.error="Watch unavailable. Click Refresh to retry."; w.paused=true; }
    }
    void reload() {
        if (rootsId) return;
        rootsId = post("roots", Json::object());
        if (!rootsId) { rootError = "Refresh failed. Try again."; return; }
        // The backend discards all references on refresh, including old search hits.
        syncId = 0; syncCursor = 0; nextSync = 0;
        roots.clear(); results.clear(); branches.clear(); opened.clear();
        console.refresh();
        selected = {}; back.clear(); forward.clear(); page = {};
        details = nullptr; inspectId = searchId = 0;
        inspectError.clear(); rootError.clear(); searchError.clear(); lastResult.clear();
        dirty = true;
    }
    void children(const string& oid, int offset = 0, bool force = false) {
        if (oid.empty() || rootsId) return;
        auto& b = branches[oid];
        if (b.pending || (b.loaded && !force && offset == b.page.offset)) return;
        b.error.clear();
        b.pending = post("children", {{"oid",oid},{"offset",offset}});
        if (!b.pending) b.error = "Request failed";
        dirty = true;
    }
    void toggle(const string& key, const string& oid) {
        if (!opened.erase(key)) {
            opened.insert(key);
            auto& b = branches[oid];
            children(oid, b.page.offset, true);
        }
        dirty = true;
    }
    void inspect(int offset) {
        if (selected.oid.empty() || rootsId) return;
        selected.offset = offset;
        inspectError.clear();
        inspectId = post("inspect", {{"oid",selected.oid},{"label",selected.label},{"offset",offset}});
        if (!inspectId) inspectError = "Request failed. Retry with Refresh.";
    }
    void select(Selection s, bool remember = true) {
        if (!s.valid() || rootsId) return;
        if (remember && selected.valid() &&
            (selected.oid != s.oid || selected.path != s.path)) {
            if (back.size() >= 64) back.pop_front();
            back.push_back(selected);
            forward.clear();
        }
        selected = std::move(s);
        resetInspector = true;
        showInspector = true;
        page = {};
        // Keep the previous JSON intact until the next poll: a table iteration
        // may still hold references to it during this click.
        if (!selected.oid.empty()) inspect(selected.offset);
        else { inspectId = 0; inspectError.clear(); }
    }
    void travel(bool previous) {
        auto& from = previous ? back : forward;
        auto& to = previous ? forward : back;
        if (from.empty()) return;
        to.push_back(selected);
        auto s = from.back(); from.pop_back();
        select(std::move(s), false);
    }
    void refreshSelected() {
        inspect(selected.offset);
        auto b = branches.find(selected.oid);
        if (b != branches.end()) children(selected.oid, b->second.page.offset, true);
    }
    void search(const string& query, const string& scope) {
        if (rootsId) return;
        results.clear(); searchError.clear();
        searchId = post("search", {{"query", query}, {"scope", scope}});
        if (!searchId) searchError = "Search failed.";
    }
    bool current(int id, const Pending& r) const {
        if (r.action == "sync") return id == syncId && r.epoch == console.epoch;
        if (r.action == "watch") return id == console.watch.pending;
        if (r.action == "roots") return id == rootsId;
        if (r.action == "inspect") return id == inspectId && r.oid == selected.oid;
        if (r.action == "search") return id == searchId;
        if (r.action != "children") return true;
        auto b = branches.find(r.oid);
        return b != branches.end() && id == b->second.pending;
    }
    void fail(int id, const string& reason) {
        auto it = pending.find(id);
        if (it == pending.end()) return;
        auto r = it->second;
        pending.erase(it);
        if (!current(id, r)) return;
        if (r.action == "sync") {
            syncId = 0; live = false;
            log.append(2, "Live updates paused: " + reason);
            return;
        } else if (r.action == "children") {
            auto& b = branches.at(r.oid);
            b.pending = 0; b.error = reason; dirty = true;
        } else if (r.action == "inspect") { inspectId = 0; inspectError = reason; }
        else if (r.action == "roots") { rootsId = 0; rootError = reason; }
        else if (r.action == "search") { searchId = 0; searchError = reason; }
        else if (r.action == "eval") recordOutput(id,r,{{"output",reason}},true);
        else if (r.action == "watch") {
            auto& w=console.watch;
            w.pending=0; w.paused=true; w.error=reason; w.values.clear();
        }
        log.append(2, r.action + ": " + reason);
    }
    void expire(Clock::time_point now = Clock::now()) {
        std::vector<int> timedOut;
        for (auto& p : pending)
            if (now - p.second.sent > std::chrono::seconds(15)) timedOut.push_back(p.first);
        for (int id : timedOut) fail(id,"No response in 15 s. Check the data source.");
    }
    void updateBranch(const string& oid, const Json& data) {
        Branch updated;
        updated.rows = nodes(data.at("items"));
        updated.page.read(data, (int)updated.rows.size());
        updated.loaded = true;
        branches.at(oid) = std::move(updated);
        dirty = true;
    }
    void mergeLive(const Json& data) {
        auto newRoots = nodes(data.at("roots"));
        for (const auto& pageData : data.at("pages")) {
            auto oid = field(pageData,"oid");
            auto it = branches.find(oid);
            // A manual reload/page change takes priority over this snapshot.
            if (it != branches.end() && !it->second.pending) updateBranch(oid,pageData);
        }
        for (const auto& id : data.at("oversized")) {
            auto it = branches.find(id.get<string>());
            if (it != branches.end() && !it->second.manualOnly) {
                it->second.manualOnly = true;
                log.append(1, "Large branch (>2000 children): use Reload children.");
            }
        }
        std::unordered_set<string> retired;
        for (const auto& item : data.at("retired")) retired.insert(item.get<string>());
        if (!retired.empty()) {
            for (const auto& oid : retired) branches.erase(oid);
            for (auto it = opened.begin(); it != opened.end();) {
                const auto pos = it->find_last_of('/');
                if (retired.count(it->substr(pos+1))) it = opened.erase(it);
                else ++it;
            }
            auto trim = [&](auto& rows) {
                rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto& row) {
                    return retired.count(row.oid) != 0;
                }), rows.end());
            };
            trim(back); trim(forward); trim(results);
            if (retired.count(selected.oid)) {
                selected = {}; details = nullptr; inspectId = 0; page = {};
                inspectError.clear();
            }
        }
        if (!selected.oid.empty() && !inspectId && field(data,"selected") == selected.oid &&
            field(details,"oid") == selected.oid && data.contains("scalars")) {
            const auto& scalars = data.at("scalars");
            for (auto& attr : details.at("attrs")) {
                auto it = scalars.find(field(attr,"name"));
                if (it != scalars.end() && it->is_string() && field(attr,"child_oid").empty())
                    attr["val"] = *it;
            }
        }
        roots = std::move(newRoots);
        rootError.clear();
        dirty = true;
    }
    void receive(const Json& msg) {
        int id = msg.at("id").get<int>();
        auto it = pending.find(id);
        if (it == pending.end()) return;
        Pending r = it->second;
        if (!current(id, r)) { pending.erase(it); return; }
        try {
            if (field(msg,"action") != r.action) throw std::runtime_error("Response action mismatch");
            if (!msg.value("ok",false)) { fail(id,msg.value("error","Request failed")); return; }
            const auto& d = msg.at("data");
            if (!d.is_object()) throw std::runtime_error("Missing response data");
            if (d.contains("error")) { fail(id, d.at("error").get<string>()); return; }
            if ((r.action == "inspect" || r.action == "children") && field(d,"oid") != r.oid)
                throw std::runtime_error("Response object mismatch");
            if (r.action == "sync") {
                mergeLive(d);
                syncId = 0;
            } else if (r.action == "roots") {
                roots = nodes(d.at("roots")); rootsId = 0; dirty = true;
                log.append(0,"Hierarchy refreshed  /  " + std::to_string(roots.size()) + " roots");
            } else if (r.action == "children") {
                updateBranch(r.oid,d);
            } else if (r.action == "inspect") {
                if (!d.at("attrs").is_array() || !d.at("methods").is_array())
                    throw std::runtime_error("Malformed inspector rows");
                page.read(d, (int)d.at("attrs").size());
                const bool isCollection = d.value("collection",false);
                details = d; selected.offset = page.offset;
                inspectId = 0; ++revision;
                if (isCollection) {
                    auto sync = [&](std::vector<Node>& values) {
                        for (auto& n : values) if (n.oid == r.oid) {
                            n.count = page.total; n.expandable = page.total > 0;
                        }
                    };
                    sync(roots); for (auto& p : branches) sync(p.second.rows);
                    dirty = true;
                }
            } else if (r.action == "search") {
                results = nodes(d.at("results")); searchId = 0;
                log.append(0,"Search returned " + std::to_string(results.size()) + " results");
            } else if (r.action == "eval") {
                if(r.epoch==console.epoch && id>resultRequest && d.contains("tree")) {
                    lastResult=field(d,"result_oid"); resultRequest=id; methodResult=false;
                }
                recordOutput(id,r,d);
                log.append(1,field(d,"output"));
            } else if (r.action == "watch") {
                auto& w=console.watch;
                const auto& values=d.at("watches");
                if(!values.is_array()) throw std::runtime_error("Invalid Watch response");
                w.values.clear();
                for(const auto& item:values) {
                    auto path=field(item,"path");
                    if(std::find(w.paths.begin(),w.paths.end(),path)!=w.paths.end()) w.values[path]=item;
                }
                w.pending=0; w.error.clear();
            } else if (r.action == "set") {
                if (d.contains("log")) log.append(1,field(d,"log"));
                if (r.epoch==console.epoch && id>resultRequest && d.contains("result_oid")) {
                    lastResult=field(d,"result_oid"); resultRequest=id; methodResult=true;
                }
                if (!selected.oid.empty() && selected.oid == field(d,"refresh_oid")) inspect(selected.offset);
            }
            pending.erase(id);
        } catch (const std::exception& e) { fail(id,e.what()); }
    }
    void batch(const string& raw) {
        if (raw.empty()) return;
        try {
            auto messages = Json::parse(raw);
            if (!messages.is_array()) throw std::runtime_error("Expected a message batch");
            for (const auto& msg : messages) {
                try { receive(msg); }
                catch (const std::exception& e) { log.append(2, e.what()); }
            }
        } catch (const std::exception& e) { log.append(2, e.what()); }
    }
};
} // namespace nxe
