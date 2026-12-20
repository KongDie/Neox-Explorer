#pragma once
#include "channel.hpp"
#include <xmoonb/desktop.hpp>
#include <algorithm>
#include <deque>
#include <cctype>
#include <sstream>

class Log final:public xmoonb::Mod {
    struct Line {uint64_t id;std::string source,text;};
    std::deque<Line> lines;
    uint64_t next=1;
    std::string filter;
    Panel panel;
public:
    explicit Log(Channel& channel) : panel(channel) {}
private:
    static std::string lower(std::string value){
        for(auto& ch:value) ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return value;
    }
    bool matches(const Line& line) const {
        return filter.empty() || lower(line.source+" "+line.text).find(filter)!=std::string::npos;
    }
    void send(const Line& line){
        if(matches(line))panel.post("row",std::to_string(line.id),line.source,line.text);
    }
public:
    void onLoad(xmoonb::Context& c) override {
        c.listen("host.log");
        c.command("logs","[filter]  list or filter the last 2000 physical lines");
        c.command("logs.clear","empty the log");
        panel.mount(c,"tools.log","lines","Log","logs");
    }
    void onEvent(xmoonb::Context&,const std::string& from,const std::string&,const std::string& data) override {
        if(from!="host" || (!panel && data.rfind("[neoxexplorer] ",0)==0)) return;
        auto pivot=data.find("] ");
        auto owner=data.size() && data[0]=='[' && pivot!=std::string::npos?data.substr(1,pivot-1):"host";
        auto text=pivot!=std::string::npos?data.substr(pivot+2):data;
        std::istringstream in(text);
        for(std::string s; std::getline(in,s);){
            if(s.size() && s.back()=='\r')s.pop_back();
            if(lines.size()==2000) {
                if(matches(lines.front())) panel.post("expire",std::to_string(lines.front().id));
                lines.pop_front();
            }
            lines.push_back({next++,owner,s});
            send(lines.back());
        }
    }
    void onCommand(xmoonb::Context& c,const std::string& name,const std::string& args) override {
        if(name=="logs.clear") lines.clear();
        else filter=lower(args);
        panel.post("begin",filter);
        for(const auto& l:lines) if(matches(l)) {
            send(l);
            if(!panel) c.log(std::to_string(l.id)+" ["+l.source+"] "+l.text);
        }
        panel.post("end");
    }
    void onUnload(xmoonb::Context&) override {panel.unmount();}
};
