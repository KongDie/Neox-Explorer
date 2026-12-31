#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <algorithm>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <cstring>

#include <filesystem>
#include <xmoonb/mod.hpp>
#include "json.hpp"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "MinHook.h"

using json = nlohmann::json;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static const GUID kIID_ID3D11Device = {0xdb6f6ddb, 0xac77, 0x4e88, {0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40}};
static const GUID kIID_ID3D11Texture2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

// ================= Python C-API =================
using PyIsInit_t   = int(*)();
using PyEnsure_t   = int(*)();
using PyRelease_t  = void(*)(int);
using PyRun_t      = int(*)(const char*);
using PyModDict_t  = void*(*)();
using PyDictGet_t  = void*(*)(void*, const char*);
using PyGetAttr_t  = void*(*)(void*, const char*);
using PyCallFunc_t = void*(*)(void*, const char*, ...);
using PyCallObj_t  = void*(*)(void*, void*);
using PyAsUtf8_t   = const char*(*)(void*);
using PyDecRef_t   = void(*)(void*);
using PyErrOcc_t   = void*(*)();
using PyErrClr_t   = void(*)();

static PyIsInit_t   pPyIsInit = nullptr;
static PyEnsure_t   pPyEnsure = nullptr;
static PyRelease_t  pPyRelease = nullptr;
static PyRun_t      pPyRun = nullptr;
static PyModDict_t  pPyModDict = nullptr;
static PyDictGet_t  pPyDictGet = nullptr;
static PyGetAttr_t  pPyGetAttr = nullptr;
static PyCallFunc_t pPyCallFunc = nullptr;
static PyCallObj_t  pPyCallObj = nullptr;
static PyAsUtf8_t   pPyAsUtf8 = nullptr;
static PyDecRef_t   pPyDecRef = nullptr;
static PyErrOcc_t   pPyErrOcc = nullptr;
static PyErrClr_t   pPyErrClr = nullptr;

static void* g_fn_submit = nullptr;
static void* g_fn_poll = nullptr;
static std::atomic<bool> g_py_ready{false};

struct Gil {
    int state = pPyEnsure();
    ~Gil() {
        if (pPyErrOcc()) pPyErrClr();
        pPyRelease(state);
    }
};

template<class T> static bool bind_api(HMODULE, T&, const char*);
#include "mcp/bridge.hpp"
#include "overlay/nxe_view.inl"
#include "overlay/dx11.inl"

extern "C" IMAGE_DOS_HEADER __ImageBase;
static HMODULE self() { return reinterpret_cast<HMODULE>(&__ImageBase); }

// Use the same interpreter selected by the NeoX loader. There is no second
// version.dll, interpreter initialization, external .py path or startup thread.
static std::wstring interpreter(const std::string& engine) {
    namespace fs = std::filesystem;
    wchar_t path[32768], text[1024];
    DWORD n = GetModuleFileNameW(self(), path, 32768);
    if (!n || n >= 32768) throw std::runtime_error("plugin path unavailable");
    auto ini = fs::path(path).parent_path().parent_path() / "loader.ini";
    GetPrivateProfileStringW(L"NeoX", L"Python", L"auto", text, 1024, ini.c_str());
    if (!_wcsicmp(text, L"off")) return {};
    GetPrivateProfileStringW(L"NeoX", L"PythonModule", L"", text, 1024, ini.c_str());
    return *text ? std::wstring(text) : fs::u8path(engine).wstring();
}

template<class T> static bool bind_api(HMODULE module, T& fn, const char* name) {
    auto proc = GetProcAddress(module, name);
    static_assert(sizeof(proc) == sizeof(fn));
    std::memcpy(&fn, &proc, sizeof(fn));
    return fn != nullptr;
}

static PyIsInit_t finalizing = nullptr;
static bool bind_python(HMODULE h) {
    if (!bind_api(h, finalizing, "Py_IsFinalizing")) bind_api(h, finalizing, "_Py_IsFinalizing");
    return bind_api(h, pPyIsInit, "Py_IsInitialized") &&
           bind_api(h, pPyEnsure, "PyGILState_Ensure") &&
           bind_api(h, pPyRelease, "PyGILState_Release") &&
           bind_api(h, pPyRun, "PyRun_SimpleString") &&
           bind_api(h, pPyModDict, "PyImport_GetModuleDict") &&
           bind_api(h, pPyDictGet, "PyDict_GetItemString") &&
           bind_api(h, pPyGetAttr, "PyObject_GetAttrString") &&
           bind_api(h, pPyCallFunc, "PyObject_CallFunction") &&
           bind_api(h, pPyCallObj, "PyObject_CallObject") &&
           bind_api(h, pPyAsUtf8, "PyUnicode_AsUTF8") &&
           bind_api(h, pPyDecRef, "Py_DecRef") &&
           bind_api(h, pPyErrOcc, "PyErr_Occurred") &&
           bind_api(h, pPyErrClr, "PyErr_Clear");
}

// The generated table holds independent UTF-8 modules in dependency order.
// Pass only string pairs to the installer. It compiles each module in its
// own namespace, with a separate filename for tracebacks.
#include "nxe_modules.inc"

static std::string start_modules(void* modules, bool resume) {
    std::string code;
    if (!resume) {
        json sources = json::array();
        for (const auto& item : python_modules)
            sources.push_back(json::array({item.name, item.source}));
        code = python_bootstrap;
        code += "\n_xmb_nxe_startup = _xmb_nxe_install(" + sources.dump() + ")\n"
                "del _xmb_nxe_install\n";
    }
    code += "try:\n"
            "    _xmb_nxe_error = next(_xmb_nxe_startup, '')\n"
            "except Exception:\n"
            "    _xmb_nxe_error = __import__('traceback').format_exc()\n"
            "if _xmb_nxe_error != 'timer_pending':\n"
            "    del _xmb_nxe_startup\n";
    if (pPyRun(code.c_str()) != 0) return "could not start Explorer Python modules";
    auto main = pPyDictGet(modules, "__main__");
    if (!main) return "Python __main__ unavailable";
    auto err = pPyGetAttr(main, "_xmb_nxe_error");
    if (!err) return "Python bootstrap status missing";
    auto detail = pPyAsUtf8(err);
    std::string message = detail ? detail : "invalid Python bootstrap status";
    pPyDecRef(err);
    if (!message.empty()) return message;
    auto dispatch = pPyDictGet(modules, "_xmb_nxe.dispatch");
    if (!dispatch) return "missing Explorer dispatch module";
    g_fn_submit = pPyGetAttr(dispatch, "nxe_submit");
    g_fn_poll = pPyGetAttr(dispatch, "nxe_poll");
    if (!g_fn_submit || !g_fn_poll) return "missing nxe_submit / nxe_poll";
    g_py_ready = true;
    return {};
}

class Explorer final : public xmoonb::Mod {
    bool started = false, installed = false, waiting = false, bound = false;
    explorer_mcp::Bridge mcp;
    int displayed = -1;
    ULONGLONG next = 0, start = 0, modules_ready = 0, timer_retry_ms = 0;
    std::wstring module;
    HMODULE python = nullptr;

    void report(xmoonb::Context& ctx, const std::string& reason) {
        waiting = false;
        ctx.log(reason);
        add_log(2, reason);
    }
public:
    void onLoad(xmoonb::Context& ctx) override {
        ctx.listen("neox.ready");
        mcp.configure(ctx);
        ctx.log("NeoX Explorer 1.3.1 | timer retry | F7 > MCP | local HTTP");
    }

    void onEvent(xmoonb::Context& ctx, const std::string& sender,
                 const std::string& topic, const std::string& data) override {
        if (sender != "host" || topic != "neox.ready" || started) return;
        module = interpreter(data);
        // Never convert an old stdio opt-in into a TCP listener.
        // Callback addresses may still be in a window's subclass chain or
        // on a present stack when the framework stops. Keep their code valid.
        HMODULE lifetime = nullptr;
        if (stopped || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(self()), &lifetime))
            return report(ctx, "Explorer cannot start in this session");
        started = true;
        installed = install_dx11_hook();
        if (!installed) return report(ctx,"DX11 overlay initialization failed");
        ctx.log("Waiting for DX11 Present | F7 / Insert");
        if (module.empty()) return report(ctx, "Python=off; object tree and console unavailable");
        waiting = true;
    }

    void onUpdate(xmoonb::Context& ctx, double) override {
        if (!started) return;
        int state = display_state.load();
        if (first_frame && state != -1 && state != displayed) {
            displayed = state;
            ctx.log(state ? "ImGui visible | F7 / Insert" : "ImGui hidden | F7 / Insert");
        }
        auto now = GetTickCount64();
        if (g_py_ready && pPyIsInit() && !(finalizing && finalizing())) {
            if (installed) service_bridge();
            mcp.update(ctx,python);
        }
        if (now < next) return;
        next = now + 200;
        if (bound && (!pPyIsInit() || (finalizing && finalizing()))) {
            if (g_py_ready.exchange(false) || timer_retry_ms) {
                timer_retry_ms = 0;
                mcp.shutdown(false);
                report(ctx, "Python stopped");
            }
            return;
        }
        if (!waiting) return;
        if (!bound) {
            if (!GetModuleHandleExW(0, module.c_str(), &python)) return;
            if (!bind_python(python)) return report(ctx, "NeoX Python C API unavailable");
            bound = true;
            if (!pPyIsInit() || (finalizing && finalizing())) return;
        }
        std::string error;
        {
            Gil gil;
            void* mods = pPyModDict();
            if (!mods) return;
            if (!start) start = now;
            if (now - start < 60000 && (!pPyDictGet(mods, "common_tools.timer") || !pPyDictGet(mods, "cc"))) {
                modules_ready = 0;
                return;
            }
            // Preserve the original two-second settling interval without
            // sleeping on the framework's update or the game's Python thread.
            if (!modules_ready) modules_ready = now;
            if (now - modules_ready < 2000) return;
            error = start_modules(mods, timer_retry_ms != 0);
        }
        if (error == "timer_pending") {
            if (!timer_retry_ms) {
                const char* reason = "Waiting for common_tools.timer (callback provider is None). Retrying automatically.";
                ctx.log(reason);
                add_log(1, reason);
            }
            timer_retry_ms = timer_retry_ms ? std::min<ULONGLONG>(timer_retry_ms * 2, 5000) : 500;
            next = now + timer_retry_ms;
            return;
        }
        if (timer_retry_ms && error.empty()) add_log(0, "Explorer engine timer ready.");
        waiting = false;
        timer_retry_ms = 0;
        if (!error.empty()) return report(ctx, error);
        if (installed) submit_py("roots", json::object());
        ctx.log("Explorer Python modules ready | nxe_submit / nxe_poll");
    }

    void onUnload(xmoonb::Context& ctx) override {
        if (!started) return;
        stopped = true;
        g_py_ready = false;
        if (timer_retry_ms && pPyIsInit() && !(finalizing && finalizing())) {
            Gil gil;
            pPyRun("_xmb_nxe_startup.close()\ndel _xmb_nxe_startup\n");
        }
        mcp.shutdown(bound && pPyIsInit() && !(finalizing && finalizing()));
        if (installed) MH_DisableHook(MH_ALL_HOOKS);
        // An in-flight frame can finish its own shutdown before returning.
        std::unique_lock<std::recursive_mutex> guard(frame_lock, std::try_to_lock);
        if (guard) {
            if (installed) finish_overlay();
            if (bound && pPyIsInit() && !(finalizing && finalizing())) {
                Gil gil;
                if (g_fn_submit) pPyDecRef(g_fn_submit);
                if (g_fn_poll) pPyDecRef(g_fn_poll);
                g_fn_submit = g_fn_poll = nullptr;
            }
            if (python) FreeLibrary(python);
        }
        ctx.log("Explorer stopped");
    }
};
XMOONB_MOD(Explorer, "neoxexplorer", "NeoX Explorer", "1.3.1", "")
