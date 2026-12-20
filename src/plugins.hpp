#pragma once
#include "channel.hpp"
#include <xmoonb/desktop.hpp>
#include <map>
#include <sstream>
class Plugins final:public xmoonb::Mod {
    struct Row {std::string version,status;bool disabled=false;};
    std::map<std::string,Row> modules;
    Panel panel;
public:
    explicit Plugins(Channel& channel) : panel(channel) {}
private:
    void draw(){
        panel.post("begin");
        for(auto& pair:modules) panel.post("row",pair.first,pair.second.version,pair.second.status,pair.second.disabled?"1":"0");
        panel.post("end");
    }
public:
    void onLoad(xmoonb::Context& c) override {
        c.listen("host.catalog");
        c.command("plugins","list installed modules");
        c.command("plugins.refresh","refresh the module panel");
        c.command("plugins.toggle","<id>  request a change for next launch");
        panel.mount(c,"tools.plugins","modules","Plugins","plugins.refresh");
    }
    void onEvent(xmoonb::Context&,const std::string& sender,const std::string&,const std::string& data) override {
        if(sender!="host") return;
        if(data.empty()){modules.clear();return;}
        std::istringstream in(data);std::string id,version,disabled,status;
        if(std::getline(in,id,'\t') && std::getline(in,version,'\t') && std::getline(in,disabled,'\t') && std::getline(in,status)){
            modules[id]={version,status,disabled=="1"};
        }
    }
    void onCommand(xmoonb::Context& c,const std::string& name,const std::string& args) override {
        if(name=="plugins.toggle"){
            auto it=modules.find(args);
            if(it==modules.end() || !panel){c.log("Unknown module or unsupported host");return;}
            if(panel.toggle(args,!it->second.disabled)) {
                it->second.disabled=!it->second.disabled;
                c.log(args+(it->second.disabled?" disabled":" enabled")+" on next restart");
                draw();
            } else c.log("Cannot update config/disabled.txt");
            return;
        }
        draw();
        if(name=="plugins") for(auto& m:modules)c.log(m.first+" "+m.second.version+" "+m.second.status);
    }
    void onUnload(xmoonb::Context&) override {panel.unmount();}
};
