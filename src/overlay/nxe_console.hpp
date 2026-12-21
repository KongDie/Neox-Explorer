#pragma once
#include "json.hpp"
#include <vector>
#include <string>
#include <deque>
#include <unordered_map>
#include <cstring>
#include <algorithm>
#include <utility>

namespace nxe {
struct CommandOutput {
    int id = 0;
    bool error = false;
    unsigned epoch = 0;
    std::string source, text, printed;
    nlohmann::json tree;
};

struct Script {
    int id;
    unsigned generation = 0;
    std::string name;
    std::vector<char> code;
    std::deque<std::string> history;
    int cursor = -1;
    std::string draft, text;
    std::deque<CommandOutput> output;
    bool plain = false, scroll = false, dirty = false;
    explicit Script(int i) : id(i), name("Script "+std::to_string(i)),code(16384,0) {}
    void replace(const std::string& content) {
        if (content.size() >= code.size()) return;
        std::memcpy(code.data(),content.c_str(),content.size()+1);
        dirty = true;
    }
    void edited() { cursor = -1; draft.clear(); dirty = true; }
    void remember(const std::string& cmd) {
        if (history.empty() || history.back()!=cmd) history.push_back(cmd);
        if (history.size()>80) history.pop_front();
        cursor = -1; draft.clear();
    }
    bool historyMove(int delta) {
        if (history.empty() || (cursor<0 && delta>0)) return false;
        if (cursor<0) { draft=code.data(); cursor=(int)history.size(); }
        cursor=(std::max)(0,cursor+delta);
        if (cursor>=(int)history.size()) {
            replace(draft); cursor=-1; draft.clear();
        } else replace(history[cursor]);
        return true;
    }
    void clearOutput() { ++generation; text.clear(); output.clear(); scroll=false; }
    void append(CommandOutput r) {
        output.push_front(std::move(r));
        if(output.size()>32) output.pop_back();
        text.clear();
        for(auto it=output.rbegin();it!=output.rend();++it) {
            if(!text.empty() && text.back()!='\n') text+='\n';
            text+=it->text;
        }
        scroll=true;
    }
};
struct WatchList {
    std::vector<std::string> paths;
    std::unordered_map<std::string,nlohmann::json> values;
    int pending=0, interval=1;
    double due=0;
    bool paused=false, visible=false;
    std::string error;
    bool add(std::string path) {
        size_t start=path.find_first_not_of(" \t");
        if(start==std::string::npos) return false;
        path=path.substr(start,path.find_last_not_of(" \t")-start+1);
        if(path.size()>160 || paths.size()>=16 ||
           std::find(paths.begin(),paths.end(),path)!=paths.end()) return false;
        paths.push_back(path); due=0; return true;
    }
    void remove(size_t i) {
        if(i>=paths.size()) return;
        values.erase(paths[i]); paths.erase(paths.begin()+i); due=0;
    }
    void reset() { values.clear(); pending=0; due=0; error.clear(); }
};
struct Console {
    std::deque<Script> scripts;
    int current=0, serial=0;
    unsigned epoch=0;
    bool guard=false;
    WatchList watch;
    Console() {
        add(); active().name="Console";
        active().replace("# Ctrl+Enter to run\ntype(sel).__name__ if sel is not None else 'Select an object'");
        active().dirty=false;
    }
    Script* find(int id) {
        for(auto& s:scripts) if(s.id==id) return &s;
        return nullptr;
    }
    Script& active() { return *find(current); }
    void add() {
        if(scripts.size()>=8) return;
        scripts.emplace_back(++serial); current=serial;
    }
    void close(int id) {
        if(scripts.size()<=1) return;
        for(auto it=scripts.begin();it!=scripts.end();++it) if(it->id==id) {
            auto next=scripts.erase(it);
            if(id==current) current=(next==scripts.end()?scripts.back():*next).id;
            return;
        }
    }
    void refresh() { ++epoch; watch.reset(); }
};
} // namespace nxe
