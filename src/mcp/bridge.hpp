#pragma once
#include "local.hpp"

namespace explorer_mcp {
// Stable CPython PyMethodDef layout (the plugin has no link-time Python dependency).
// The engine timer consumes the one-shot permit just before starting full Python.
// A revocation from the render thread need not wait for the next host update.
struct MethodDef {
    const char* name;
    void* (*call)(void*,void*);
    int flags;
    const char* doc;
};
static void* (*boolFromLong)(long);
static unsigned long long (*asUnsigned)(void*);
static void* takePermit(void*,void* argument) {
    uint64_t ticket=asUnsigned(argument);
    if(pPyErrOcc()) return nullptr;
    return boolFromLong(ticket && ui.permit.compare_exchange_strong(ticket,0));
}
class Bridge {
    void* exchange = nullptr;
    void* authorize = nullptr;
    std::string invoke(const char* payload) {
        Gil gil;
        void* result = authorize ? pPyCallFunc(exchange,"sO",payload,authorize)
                                 : pPyCallFunc(exchange,"s",payload);
        if (!result) return R"({"error":"Explorer backend unavailable"})";
        const char* decoded = pPyAsUtf8(result);
        std::string text = decoded ? decoded : R"({"error":"Invalid backend reply"})";
        pPyDecRef(result);
        return text;
    }
    void bind(HMODULE python) {
        Gil gil;
        void* modules = pPyModDict();
        void* main = modules ? pPyDictGet(modules,"__main__") : nullptr;
        void* core = main ? pPyGetAttr(main,"_xmb_nxe_core") : nullptr;
        if (core) {
            exchange = pPyGetAttr(core,"nxe_mcp_exchange");
            pPyDecRef(core);
        }
        if (!exchange) throw std::runtime_error("Missing MCP backend");
        static MethodDef check{"take_console_permit",takePermit,0x0008 /* METH_O */,nullptr};
        void* (*makeFunction)(MethodDef*,void*,void*)=nullptr;
        if (bind_api(python,makeFunction,"PyCFunction_NewEx") &&
            bind_api(python,boolFromLong,"PyBool_FromLong") &&
            bind_api(python,asUnsigned,"PyLong_AsUnsignedLongLong"))
            authorize=makeFunction(&check,nullptr,nullptr);
    }
    void notice(const std::string& text) {
        std::lock_guard<std::mutex> guard(ui.lock);
        ui.notice=text;
    }
public:
    void configure(xmoonb::Context& ctx) {
        int port=parsePort(ctx.setting("mcp_port"));
        ui.preferred=port?port:defaultPort;
    }
    void update(xmoonb::Context& ctx, HMODULE python) {
        const int want=ui.target.load();
        if (!want) {
            if (ui.port) { shutdown(true); ctx.log("MCP off"); }
            return;
        }
        try {
            if (!ui.port) {
                if (want<1 || want>65535) throw std::runtime_error("Invalid TCP port");
                bind(python);
                startHttp(want);
                auto saved=ctx.setting("mcp_key");
                bool reset=ui.resetKey.exchange(false);
                std::string key;
                if (!reset && !saved.empty()) key=protectKey(saved,true);
                bool remembered=true;
                if (key.empty()) {
                    key=randomKey();
                    auto protectedValue=protectKey(key,false);
                    remembered=!protectedValue.empty() && ctx.save("mcp_key",protectedValue);
                }
                if (ctx.setting("mcp_port")!=std::to_string(want) && !ctx.save("mcp_port",std::to_string(want)))
                    remembered=false;
                {
                    std::lock_guard<std::mutex> guard(ui.lock);
                    ui.key=key;
                    ui.notice=remembered?"":"Could not save settings. Copy the token again next time.";
                }
                ui.preferred=want;
                ui.port=want;
                ctx.log("MCP ready | "+address(want));
            }
            tickHttp([this](const char* payload){ return invoke(payload); });
        } catch (const std::exception& e) {
            shutdown(true);
            notice(e.what());
            ctx.log(std::string("MCP stopped: ")+e.what());
        }
    }
    void shutdown(bool pythonReady) {
        ui.target=0;
        ui.port=0;
        ui.setLevel(Level::Off);
        {
            std::lock_guard<std::mutex> guard(ui.lock);
            ui.key.clear();
        }
        stopHttp();
        if (exchange && pythonReady) {
            invoke("reset");
            Gil gil;
            pPyDecRef(exchange);
            if (authorize) pPyDecRef(authorize);
        }
        exchange=nullptr;
        authorize=nullptr;
    }
};
} // namespace explorer_mcp
