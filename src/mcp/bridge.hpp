#pragma once
#include "local.hpp"

namespace explorer_mcp {
class Bridge {
    void* exchange = nullptr;
    bool consoleWasOn = false;
    std::string invoke(const char* payload) {
        Gil gil;
        void* result = pPyCallFunc(exchange,"s",payload);
        if (!result) return R"({"error":"Explorer backend unavailable"})";
        const char* decoded = pPyAsUtf8(result);
        std::string text = decoded ? decoded : R"({"error":"Invalid backend reply"})";
        pPyDecRef(result);
        return text;
    }
    void bind() {
        Gil gil;
        void* modules = pPyModDict();
        void* main = modules ? pPyDictGet(modules,"__main__") : nullptr;
        void* core = main ? pPyGetAttr(main,"_xmb_nxe_core") : nullptr;
        if (core) {
            exchange = pPyGetAttr(core,"nxe_mcp_exchange");
            pPyDecRef(core);
        }
        if (!exchange) throw std::runtime_error("Missing MCP backend");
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
    void update(xmoonb::Context& ctx) {
        const int want=ui.target.load();
        if (!want) {
            if (ui.port) { shutdown(true); ctx.log("MCP off"); }
            return;
        }
        try {
            if (!ui.port) {
                if (want<1 || want>65535) throw std::runtime_error("Invalid TCP port");
                bind();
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
            if (consoleWasOn && !ui.console) ui.clearConsole();
            consoleWasOn=ui.console;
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
        ui.console=false;
        consoleWasOn=false;
        ui.clearConsole();
        {
            std::lock_guard<std::mutex> guard(ui.lock);
            ui.key.clear();
        }
        stopHttp();
        if (exchange && pythonReady) {
            invoke("reset");
            Gil gil;
            pPyDecRef(exchange);
        }
        exchange=nullptr;
    }
};
} // namespace explorer_mcp
