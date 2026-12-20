#include "explorer.hpp"
#include "inspector.hpp"
#include "schema.hpp"
#include "console.hpp"
#include "log.hpp"
#include "plugins.hpp"
#include <filesystem>
#include <fstream>
#include <set>

namespace fs=std::filesystem;
extern "C" IMAGE_DOS_HEADER __ImageBase;

// Only update the host's explicit disabled-ID list. Retain comments and
// unrelated entries, and refuse replacement if another editor changed it.
bool Panel::toggle(const std::string& id,bool disable) {
    try {
        std::wstring path(32768,0);
        auto size=GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase),path.data(),DWORD(path.size()));
        if(!size || size>=path.size()) return false;
        path.resize(size);
        auto plugin=fs::path(path).parent_path();
        if(_wcsicmp(plugin.filename().c_str(),L"plugin")) return false;
        auto dir=plugin.parent_path()/L"config";
        auto target=dir/L"disabled.txt";
        if(GetFileAttributesW(dir.c_str())&FILE_ATTRIBUTE_REPARSE_POINT) return false;
        auto read=[&]() {
            if(!fs::exists(fs::symlink_status(target))) return std::string{};
            if((GetFileAttributesW(target.c_str())&FILE_ATTRIBUTE_REPARSE_POINT) ||
               !fs::is_regular_file(target) || fs::file_size(target)>65536)
                throw std::runtime_error("invalid config");
            std::ifstream file(target,std::ios::binary);
            if(!file) throw std::runtime_error("config unavailable");
            return std::string(std::istreambuf_iterator<char>(file),{});
        };
        auto original=read();
        bool bom=original.rfind("\xef\xbb\xbf",0)==0;
        std::istringstream in(original.substr(bom?3:0));
        std::string data=bom?"\xef\xbb\xbf":"",line;
        while(std::getline(in,line)){
            auto first=line.find_first_not_of(" \t\r");
            if(first==std::string::npos || line.substr(first,line.find_last_not_of(" \t\r")-first+1)!=id)
                data+=line+"\n";
        }
        if(disable) data+=id+"\n";
        if(data.size()>65536) return false;
        auto tmp=dir/(L".neox-"+std::to_wstring(GetCurrentProcessId())+L".tmp");
        HANDLE fd=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(fd==INVALID_HANDLE_VALUE) return false;
        DWORD written=0;
        bool ok=WriteFile(fd,data.data(),DWORD(data.size()),&written,nullptr) && written==data.size();
        CloseHandle(fd);
        try {
            if(ok && read()==original && MoveFileExW(tmp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        } catch(...) {}
        DeleteFileW(tmp.c_str());
    } catch(...) {}
    return false;
}

class Suite final : public xmoonb::Mod {
    Channel channel;
    Explorer tree{channel};
    Inspector fields{channel};
    Schema schema;
    Log log{channel};
    Console console{channel};
    Plugins plugins{channel};
    std::thread ui;
    bool neox=false;
    using Text=std::string;
    using Context=xmoonb::Context;
    std::map<Text,xmoonb::Mod*> handlers;
    void bind(xmoonb::Mod& part,std::initializer_list<const char*> names) {
        for(auto name:names) handlers.emplace(name,&part);
    }
    void close() {
        channel.quit=true;
        if(ui.joinable()) ui.join();
    }
    void process(Context& c,const Text& line) {
        auto split=line.find(' ');
        Text key=line.substr(0,split);
        if(key=="@shown" || key=="@hidden") {
            c.log(key=="@shown"?"F7 window shown":"F7 window hidden");
            return;
        }
        if(key=="@error") {c.log(line);return;}
        if(handlers.count(key) || key=="explorer.toggle") {
            onCommand(c,key,split==Text::npos?"":line.substr(split+1));
            return;
        }
        // Forward other mods' commands through the host's deferred queue.
        // Never call the host's command dispatcher recursively.
        if(neox) {
            auto version=GetModuleHandleW(L"version.dll");
            auto proc=version?GetProcAddress(version,"XMoonB_PostCommand"):nullptr;
            int (*post)(const char*)=nullptr;
            static_assert(sizeof(post)==sizeof(proc));
            std::memcpy(&post,&proc,sizeof(post));
            if(post && post(line.c_str())) return;
        }
        c.log("Unknown command or host busy: "+key);
    }
public:
    ~Suite() override {close();}
    void onLoad(Context& c) override {
        tree.onLoad(c);fields.onLoad(c);schema.onLoad(c);
        log.onLoad(c);console.onLoad(c);plugins.onLoad(c);
        c.listen("host.started");
        c.listen("host.stopping");
        c.command("explorer.toggle","show or hide the native Explorer window");
        bind(tree,{"objects"});
        bind(fields,{"inspect"});
        if(c.find<NXGameV1>(NX_GAME,NX_GAME_VERSION)) {
            bind(tree,{"children","search","select","tree.refresh"});
            bind(fields,{"edit","invoke","back","forward","inspector.refresh"});
            bind(schema,{"gameapi"});
        }
        bind(log,{"logs","logs.clear"});
        bind(console,{"py","history","console.clear"});
        bind(plugins,{"plugins","plugins.refresh","plugins.toggle"});
    }
    void onEvent(Context& c,const Text& sender,const Text& topic,const Text& data) override {
        if(topic=="host.started" && sender=="host" && !ui.joinable()) {
            neox=data=="neox";
            ui=std::thread(runWindow,std::ref(channel));
        } else if(topic=="host.stopping" && sender=="host") {
            channel.quit=true;
        } else if(topic=="host.catalog") plugins.onEvent(c,sender,topic,data);
        else if(topic=="host.log") log.onEvent(c,sender,topic,data);
        else if(topic=="xmoonb.selected" || topic=="game.scene"){
            fields.onEvent(c,sender,topic,data);
            if(topic=="game.scene" && sender=="host") channel.send("tree.refresh");
        }
    }
    void onCommand(Context& c,const Text& key,const Text& args) override {
        if(key=="explorer.toggle") {channel.post({"ui","toggle",{},{},{},{}});return;}
        auto it=handlers.find(key);
        if(it!=handlers.end()) it->second->onCommand(c,key,args);
    }
    void onUpdate(Context& c,double) override {
        for(int i=0;i<12;i++){
            auto line=channel.next();
            if(line.empty()) break;
            if(line=="@ready") c.log("F7 ready | NeoX Explorer");
            else process(c,line);
        }
    }
    void onUnload(Context& c) override {
        close();
        plugins.onUnload(c);console.onUnload(c);log.onUnload(c);
        schema.onUnload(c);fields.onUnload(c);tree.onUnload(c);
        c.log("Explorer stopped");
    }
};
XMOONB_MOD(Suite,"neoxexplorer","NeoX Explorer","1.0.0","")
