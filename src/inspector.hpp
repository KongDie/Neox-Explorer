#pragma once
#include "channel.hpp"
#include <xmoonb/view.hpp>
#include <xmoonb/desktop.hpp>
#include <cctype>

class Inspector final : public xmoonb::Mod {
    std::optional<xmoonb::ObjectView> view;
    const NXObjectsV1* legacy=nullptr;
    using Text=std::string;
    using In=std::istringstream;
    Panel panel;
public:
    explicit Inspector(Channel& channel) : panel(channel) {}
private:
    static void NX_CALL oldField(void* user,const char* name,const char* value) noexcept {
        try {static_cast<xmoonb::Context*>(user)->log(Text(name)+" = "+value);}catch(...) {}
    }
    static Text token(In& in) {
        Text s;
        if(!(in>>std::quoted(s))) throw xmoonb::GameError(NXG_BAD_ARGUMENT);
        return s;
    }
    static void end(In& in){
        if(!(in>>std::ws).eof()) throw xmoonb::GameError(NXG_BAD_ARGUMENT);
    }
    template<class T> static T number(In& in) {
        In part(token(in));part.imbue(std::locale::classic());
        T v{};
        if(!(part>>v) || !part.eof()) throw xmoonb::GameError(NXG_TYPE_ERROR);
        return v;
    }
    static NXGameValue parse(In& in,uint32_t kind){
        using xmoonb::game_detail::pack;
        switch(kind){
            case NXG_TEXT:return pack(token(in));
            case NXG_BOOL:{
                auto s=token(in);
                if(s=="true" || s=="1") return pack(true);
                if(s=="false" || s=="0") return pack(false);
                break;
            }
            case NXG_INT:return pack(number<int64_t>(in));
            case NXG_NUMBER:return pack(number<double>(in));
            case NXG_VEC3:return pack(xmoonb::Vec3{number<double>(in),number<double>(in),number<double>(in)});
        }
        throw xmoonb::GameError(NXG_TYPE_ERROR);
    }
    static void row(xmoonb::Context& c,const xmoonb::GameObject& obj){
        auto info=obj.info();Text path=info.path;
        for(size_t i=0;(i=path.find('/',i))!=Text::npos;i+=3) path.replace(i,1," / ");
        c.log(path+" ("+info.type+") #"+std::to_string(info.id));
    }
    static void change(xmoonb::Context& c,const xmoonb::GameObject& obj,In& in,bool set){
        auto key=token(in);
        for(auto& m:obj.members()) if(key==m.name) {
            if(set && m.flags==NXG_GET) throw xmoonb::GameError(NXG_READ_ONLY);
            if(set==(m.flags==NXG_CALL)) throw xmoonb::GameError(NXG_TYPE_ERROR);
            if(m.count>NXG_MAX_ARGS) throw xmoonb::GameError(NXG_BAD_ARGUMENT);
            std::vector<NXGameValue> args;
            if(set) args.push_back(parse(in,m.result));
            else for(uint32_t i=0;i<m.count;++i) args.push_back(parse(in,m.args[i]));
            end(in);  // Validate the entire command before dispatching a mutation.
            auto v=obj.access(set?NXG_SET:NXG_CALL,key,args.data(),static_cast<uint32_t>(args.size()),set?0u:m.result);
            c.log(key+" -> "+xmoonb::valueText(v));
            return;
        }
        throw xmoonb::GameError(NXG_UNKNOWN_MEMBER);
    }
    std::vector<Text> history;
    size_t cursor=0;
    void display(xmoonb::Context& c, const xmoonb::GameObject& obj,bool echo,bool record) {
        const auto info=obj.info();
        const auto id="#"+std::to_string(info.id);
        if(record && (history.empty() || history[cursor]!=id)){
            if(!history.empty()) history.resize(cursor+1);
            history.push_back(id);
            if(history.size()>100) history.erase(history.begin());
            cursor=history.size()-1;
        }
        if(echo) row(c,obj);
        panel.post("focus",id);
        panel.post("begin",id,info.path,info.type);
        for(auto& m:obj.members()){
            if(m.flags==NXG_CALL) {
                panel.post("row","call",m.name,xmoonb::kindName(m.result),xmoonb::signature(m));
                if(echo) c.log(xmoonb::signature(m));
                continue;
            }
            try{
                auto v=xmoonb::valueText(obj.access(NXG_GET,m.name,nullptr,0,m.result));
                panel.post("row",m.flags&NXG_SET?"edit":"read",m.name,xmoonb::kindName(m.result),v);
                if(echo) c.log(Text(m.name)+" = "+v+((m.flags&NXG_SET)?"":" [read only]"));
            }catch(const xmoonb::GameError& e){
                if(e.code==NXG_STALE) throw;
                panel.post("row","read",m.name,"error",e.what());
                if(echo) c.log(Text(m.name)+" <"+e.what()+">");
            }
        }
        panel.post("end",cursor?"1":"0",cursor+1<history.size()?"1":"0");
    }
    void error(xmoonb::Context& c,const xmoonb::GameError& e) {
        if(e.code==NXG_STALE || e.code==NXG_MISSING) {
            panel.post("focus","");
            panel.post("begin","","Object unavailable","");
            panel.post("end",cursor?"1":"0",cursor+1<history.size()?"1":"0");
        }
        c.log(e.code==NXG_CONFLICT?"ambiguous object, use full path":e.what());
    }
public:
    void onLoad(xmoonb::Context& c) override {
        if(auto* s=c.find<NXGameV1>(NX_GAME,NX_GAME_VERSION)) {
            view.emplace(*s);
            c.listen("xmoonb.selected");
            c.listen("game.scene");
            c.command("edit","<path|#id> <field> <value>  write a declared property");
            c.command("invoke","<path|#id> <method> [args...]  call a declared method");
            c.command("inspector.refresh","refresh selected object");
            c.command("back","previous object");
            c.command("forward","next object");
            panel.mount(c,"tools.inspector","fields","Inspector","inspector.refresh");
        } else legacy=&c.require<NXObjectsV1>(NX_OBJECTS);
        c.command("inspect","<object>  show public fields");
    }
    void onEvent(xmoonb::Context& c,const Text& source,const Text& topic,const Text& args) override {
        if(topic=="game.scene" && source=="host") {
            history.clear();cursor=0;
            panel.post("focus","");panel.post("begin","","Select an object");panel.post("end");return;
        }
        if(source=="neoxexplorer" && topic=="xmoonb.selected"){
            try {display(c,view->resolve(args),false,true);}catch(const xmoonb::GameError& e){error(c,e);}
        }
    }
    void onCommand(xmoonb::Context& c,const Text& name,const Text& args) override {
        if(legacy) {
            if(!legacy->inspect(legacy->self,args.c_str(),oldField,&c)) c.log("unknown object");
            return;
        }
        try {
            if(name=="back" || name=="forward" || name=="inspector.refresh"){
                if(history.empty()) return;
                if(name=="back" && cursor>0) --cursor;
                if(name=="forward" && cursor+1<history.size()) ++cursor;
                display(c,view->resolve(history[cursor]),name!="inspector.refresh",false);return;
            }
            In in(args);auto obj=view->resolve(token(in));
            if(name=="inspect") {end(in);display(c,obj,true,true);}
            else {
                change(c,obj,in,name=="edit");
                if(panel) display(c,obj,false,true);
            }
        }catch(const xmoonb::GameError& e){error(c,e);}
    }
    void onUnload(xmoonb::Context&) override {panel.unmount();}
};
