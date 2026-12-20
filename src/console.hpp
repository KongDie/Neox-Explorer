#pragma once
#include "channel.hpp"
#include <xmoonb/desktop.hpp>
#include <deque>

class Console final:public xmoonb::Mod {
    Panel panel;
public:
    explicit Console(Channel& channel) : panel(channel) {}
private:
    std::deque<std::string> history;
    const XMBPythonV1* python=nullptr;
    static void NX_CALL output(void* ptr,const char* text) noexcept {
        try{*static_cast<std::string*>(ptr)=text?text:"";}catch(...){}
    }
public:
    void onLoad(xmoonb::Context& c) override {
        python=c.find<XMBPythonV1>("xmoonb.python");
        c.command("py","<source>  run in the local developer console");
        c.command("history","show the last 64 submissions");
        c.command("console.clear","clear output");
        panel.mount(c,"tools.console","editor","Python Console");
        panel.post("snippet","Selected object","print(sel.path if sel else 'Select an object')");
        panel.post("snippet","Object tree","for node in objects.children():\n    print(node.path, node.type)");
        panel.post("snippet","Inspect","if sel:\n    for field in objects.request('inspect', {'oid': sel.oid})['attrs']:\n        print(field['name'], field['value'])");
        panel.post("state",python?"enabled":"disabled");
    }
    void onCommand(xmoonb::Context& c,const std::string& name,const std::string& src) override {
        if(name=="console.clear") {panel.post("clear");return;}
        if(name=="history") {
            for(auto& entry:history) c.log(entry);
            return;
        }
        if(!python){c.log("Python execution is unavailable in this host.");return;}
        if(src.empty() || src.size()>32768) {c.log("Expected 1 to 32768 bytes of Python");return;}
        if(history.empty() || history.back()!=src)history.push_back(src);
        if(history.size()>64)history.pop_front();
        std::string out;
        int rc=python->run(python->self,src.c_str(),output,&out);
        panel.post("output",src,out,rc?"ok":"error");
        if(!out.empty())c.log(out);
    }
    void onUnload(xmoonb::Context&) override {panel.unmount();}
};
