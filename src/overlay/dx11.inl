// ================= DX11 & WndProc Hook =================
using Present_t = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffers_t = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

static Present_t oPresent = nullptr;
static ResizeBuffers_t oResizeBuffers = nullptr;
static WNDPROC oWndProc = nullptr;

static IDXGISwapChain* g_last_sc = nullptr;
static ID3D11Texture2D* g_last_backbuf = nullptr;
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
static bool g_imgui_init = false;
static std::recursive_mutex frame_lock;
static std::atomic<bool> stopped{false}, first_frame{false};
static std::atomic<unsigned> toggles{0};
static std::atomic<int> display_state{-1};
static void finish_overlay();

static LRESULT CALLBACK hkWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    std::unique_lock<std::recursive_mutex> guard(frame_lock, std::try_to_lock);
    if (stopped) return CallWindowProcW(oWndProc, hWnd, msg, wParam, lParam);
    if (msg == WM_KEYDOWN && (wParam == VK_F7 || wParam == VK_INSERT)) {
        // Ignore key auto-repeat. Only the frame thread writes ImGui state.
        if (!(lParam & (1LL << 30))) ++toggles;
        return 0;
    }
    if (guard && g_show_ui && g_imgui_init) {
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return 1;
        ImGuiIO& io = ImGui::GetIO();
        if (io.WantCaptureMouse && msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return 1;
        if (io.WantCaptureKeyboard && (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR)) return 1;
        if (msg == WM_SETCURSOR) {
            SetCursor(LoadCursorA(nullptr, IDC_ARROW));
            return 1;
        }
    }
    if (guard) guard.unlock();
    return CallWindowProcW(oWndProc, hWnd, msg, wParam, lParam);
}

static HRESULT WINAPI hkResizeBuffers(IDXGISwapChain* sc, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags) {
    {
        std::lock_guard<std::recursive_mutex> guard(frame_lock);
        if (g_rtv && sc == g_last_sc) {
            g_rtv->Release();
            g_rtv = nullptr;
            g_last_backbuf = nullptr;
        }
    }
    return oResizeBuffers(sc, BufferCount, Width, Height, NewFormat, SwapChainFlags);
}

static void init_imgui_for_swapchain(IDXGISwapChain* sc) {
    if (FAILED(sc->GetDevice(kIID_ID3D11Device, (void**)&g_device)) || !g_device) return;
    g_device->GetImmediateContext(&g_context);
    DXGI_SWAP_CHAIN_DESC desc;
    if (FAILED(sc->GetDesc(&desc)) || !desc.OutputWindow) {
        g_context->Release(); g_context = nullptr;
        g_device->Release(); g_device = nullptr;
        return;
    }
    g_hwnd = desc.OutputWindow;
    g_last_sc = sc;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    apply_ue_style();

    const char* font_path = "C:\\Windows\\Fonts\\msyh.ttc";
    if (GetFileAttributesA(font_path) == INVALID_FILE_ATTRIBUTES) font_path = "C:\\Windows\\Fonts\\simhei.ttf";
    if (GetFileAttributesA(font_path) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(font_path, 16.0f, nullptr, io.Fonts->GetGlyphRangesChineseFull());
    }

    if (!ImGui_ImplWin32_Init(g_hwnd) || !ImGui_ImplDX11_Init(g_device, g_context)) {
        finish_overlay();
        return;
    }
    oWndProc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)hkWndProc);
    if (!oWndProc) { finish_overlay(); return; }
    g_imgui_init = true;
    add_log(0, "DX11 ImGui Overlay initialized. Press F7 or Insert to toggle.");
}

static void render_overlay(IDXGISwapChain* sc) {
    if (!g_imgui_init) {
        init_imgui_for_swapchain(sc);
    }
    if (!g_imgui_init) {
        return;
    }

    DXGI_SWAP_CHAIN_DESC desc;
    if (FAILED(sc->GetDesc(&desc))) {
        return;
    }

    // 最小化时跳过绘制，防止 ImGui 在 0x0 分辨率下挤飞窗口
    if (IsIconic(desc.OutputWindow)) {
        return;
    }

    // 检查 Device 是否被游戏重建
    ID3D11Device* cur_dev = nullptr;
    if (SUCCEEDED(sc->GetDevice(kIID_ID3D11Device, (void**)&cur_dev)) && cur_dev) {
        if (cur_dev != g_device) {
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            g_last_backbuf = nullptr;
            ImGui_ImplDX11_Shutdown();
            if (g_context) { g_context->Release(); g_context = nullptr; }
            if (g_device)  { g_device->Release();  g_device = nullptr; }
            g_device = cur_dev;
            g_device->GetImmediateContext(&g_context);
            ImGui_ImplDX11_Init(g_device, g_context);
            add_log(0, "DX11 Device rebuilt, overlay re-bound.");
        } else {
            cur_dev->Release();
        }
    }

    // 检查 SwapChain 指针是否变化
    if (sc != g_last_sc) {
        if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
        g_last_backbuf = nullptr;
        g_last_sc = sc;
        add_log(0, "SwapChain changed, RTV reset.");
    }

    // 仅在窗口句柄变化时迁移输入处理，保留其他窗口子类的调用顺序。
    if (desc.OutputWindow != g_hwnd) {
        if (oWndProc && g_hwnd && (WNDPROC)GetWindowLongPtrW(g_hwnd, GWLP_WNDPROC) == hkWndProc) SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
        ImGui_ImplWin32_Shutdown();
        g_hwnd = desc.OutputWindow;
        ImGui_ImplWin32_Init(g_hwnd);
        oWndProc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)hkWndProc);
        add_log(0, "Window handle changed, WndProc re-hooked.");
    }

    // 永远确保 RTV 与当前 BackBuffer 匹配
    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, kIID_ID3D11Texture2D, (void**)&bb)) && bb) {
        if (bb != g_last_backbuf || !g_rtv) {
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            g_device->CreateRenderTargetView(bb, nullptr, &g_rtv);
            g_last_backbuf = bb;
        }
        bb->Release();
    }

    if (toggles.exchange(0) & 1) g_show_ui = !g_show_ui;
    poll_py_results();

    ImGui::GetIO().MouseDrawCursor = g_show_ui;
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    if (g_show_ui) {
        draw_navbar();
        draw_object_explorer();
        draw_inspector();
        draw_console();
        draw_log();
        if (g_reset_layout) g_reset_layout = false;
    }

    ImGui::EndFrame();
    ImGui::Render();
    if (g_rtv) {
        // Leave the host's color/depth targets as we found them.
        ID3D11RenderTargetView* color[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ID3D11DepthStencilView* depth = nullptr;
        g_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, color, &depth);
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, color, depth);
        for (auto* target : color) if (target) target->Release();
        if (depth) depth->Release();
        display_state = g_show_ui ? 1 : 0;
        first_frame = true;
    }
}

static HRESULT WINAPI hkPresent(IDXGISwapChain* sc, UINT SyncInterval, UINT Flags) {
    if (!stopped && !(Flags & DXGI_PRESENT_TEST)) {
        std::lock_guard<std::recursive_mutex> guard(frame_lock);
        if (!stopped) render_overlay(sc);
        if (stopped) finish_overlay();
    }
    return oPresent(sc, SyncInterval, Flags);
}

static void finish_overlay() {
    if (g_hwnd && oWndProc && (WNDPROC)GetWindowLongPtrW(g_hwnd, GWLP_WNDPROC) == hkWndProc)
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
    if (ImGui::GetCurrentContext()) {
        if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown();
        if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
    g_hwnd = nullptr;
    g_last_backbuf = nullptr;
    g_last_sc = nullptr;
    g_imgui_init = false;
}

static bool install_dx11_hook() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NXEDummyDX11";
    RegisterClassExW(&wc);
    HWND hDummy = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);

    if (!hDummy) { UnregisterClassW(wc.lpszClassName, wc.hInstance); return false; }
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hDummy;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* pSC = nullptr;
    ID3D11Device* pDev = nullptr;
    ID3D11DeviceContext* pCtx = nullptr;
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &pSC, &pDev, &fl, &pCtx);
    if (FAILED(hr) || !pSC) {
        if (hDummy) DestroyWindow(hDummy);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    void** vtbl = *(void***)pSC;
    void* addrPresent = vtbl[8];
    void* addrResize  = vtbl[13];
    pSC->Release();
    pCtx->Release();
    pDev->Release();
    DestroyWindow(hDummy);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (MH_Initialize() != MH_OK) return false;
    if (MH_CreateHook(addrPresent, (void*)&hkPresent, (void**)&oPresent) != MH_OK ||
        MH_CreateHook(addrResize, (void*)&hkResizeBuffers, (void**)&oResizeBuffers) != MH_OK ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    return true;
}
