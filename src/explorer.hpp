#pragma once
#include "channel.hpp"
#include <xmoonb/view.hpp>
#include <xmoonb/desktop.hpp>
#include <cctype>

class Explorer final : public xmoonb::Mod {
    std::optional<xmoonb::ObjectView> view;
    const NXObjectsV1* legacy=nullptr;
    using Text=std::string;
    using In=std::istringstream;
    Panel panel;
public:
    explicit Explorer(Channel& channel) : panel(channel) {}
private:
    static void NX_CALL oldObject(void* user,const char* id,const char* type,const char* parent) noexcept {
        try {
            static_cast<xmoonb::Context*>(user)->log((parent[0]?Text(parent)+" / ":"")+id+" ("+type+")");
        }catch(...) {}
    }
    static Text lower(Text s){
        for(auto& c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    static Text token(In& in) {
        Text s;
        if(!(in>>std::quoted(s))) throw xmoonb::GameError(NXG_BAD_ARGUMENT);
        return s;
    }
    static void end(In& in){
        if(!(in>>std::ws).eof()) throw xmoonb::GameError(NXG_BAD_ARGUMENT);
    }
    static void row(xmoonb::Context& c,const xmoonb::GameObject& obj){
        auto info=obj.info();Text path=info.path;
        for(size_t i=0;(i=path.find('/',i))!=Text::npos;i+=3) path.replace(i,1," / ");
        c.log(path+" ("+info.type+") #"+std::to_string(info.id));
    }
    void list(xmoonb::Context& c, const Text& filter, bool echo) {
        auto rows=view->all();
        const auto query=lower(filter);
        panel.post("begin",filter);
        for(const auto& item:rows) {
            const auto info=item.info();
            if(!query.empty() && lower(Text(info.path)+" "+info.type).find(query)==Text::npos) continue;
            panel.post("row",std::to_string(info.id),std::to_string(info.parent),info.path,info.type);
            if(echo) row(c,item);
        }
        panel.post("end");
    }
public:
    void onLoad(xmoonb::Context& c) override {
        if(auto* s=c.find<NXGameV1>(NX_GAME,NX_GAME_VERSION)) {
            view.emplace(*s);
            c.command("children","<path|#id>  immediate children");
            c.command("search","<text>  match paths and types");
            c.command("select","<path|#id>  publish the selected object");
            c.command("tree.refresh","[filter]  rebuild the hierarchy");
            panel.mount(c,"tools.explorer","tree","Object Explorer","tree.refresh");
        } else legacy=&c.require<NXObjectsV1>(NX_OBJECTS);
        c.command("objects","list host objects");
    }
    void onCommand(xmoonb::Context& c,const Text& name,const Text& args) override {
        try {
            if(legacy){legacy->enumerate(legacy->self,oldObject,&c);return;}
            if(name=="objects" || name=="tree.refresh" || name=="search"){
                list(c,name=="objects"?"":args,name!="tree.refresh");return;
            }
            In in(args); auto obj=view->resolve(token(in));end(in);
            if(name=="children") {
                for(auto& child:obj.children()) row(c,child);
                return;
            }
            auto id="#"+std::to_string(obj.id());
            panel.post("focus",id);
            c.emit("xmoonb.selected",id);
            if(!panel) row(c,obj);
        } catch(const xmoonb::GameError& e){
            c.log(e.code==NXG_CONFLICT?"ambiguous object, use full path":e.what());
        }
    }
    void onUnload(xmoonb::Context&) override {panel.unmount();}
};
