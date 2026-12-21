// Local DX11 surface for the package tests. No game or desktop capture.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <cstring>

static HWND window;
static IDXGISwapChain* chain;
static ID3D11Device* device;
static ID3D11DeviceContext* context;

extern "C" __declspec(dllexport) int setup() {
    window = CreateWindowExW(0,L"STATIC",L"Explorer test",WS_POPUP,0,0,1280,720,
                             nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!window) return -1;
    DXGI_SWAP_CHAIN_DESC d{};
    d.OutputWindow=window;
    d.BufferCount=1;
    d.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.SampleDesc.Count=1;
    d.SwapEffect=DXGI_SWAP_EFFECT_SEQUENTIAL;
    d.Windowed=TRUE;
    return D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,
        nullptr,0,D3D11_SDK_VERSION,&d,&chain,&device,nullptr,&context);
}

extern "C" __declspec(dllexport) void key(int vk) {
    SendMessageW(window,WM_KEYDOWN,vk,1);
    SendMessageW(window,WM_KEYDOWN,vk,0x40000001); // held key
    SendMessageW(window,WM_KEYUP,vk,0xc0000001);
}

extern "C" __declspec(dllexport) void character(int ch) {
    SendMessageW(window, WM_CHAR, (WPARAM)ch, 1);
}

extern "C" __declspec(dllexport) void mouse(int x, int y, int button) {
    LPARAM pos = MAKELPARAM(x, y);
    SendMessageW(window, WM_MOUSEMOVE, 0, pos);
    if (button) SendMessageW(window, button > 0 ? WM_LBUTTONDOWN : WM_LBUTTONUP,
                             button > 0 ? MK_LBUTTON : 0, pos);
}

extern "C" __declspec(dllexport) int resize() {
    return chain->ResizeBuffers(1,1024,640,DXGI_FORMAT_UNKNOWN,0);
}

extern "C" __declspec(dllexport) int frame(unsigned char* rgba) {
    ID3D11Texture2D *buffer=nullptr,*staging=nullptr;
    ID3D11RenderTargetView* rtv=nullptr;
    if (FAILED(chain->GetBuffer(0,__uuidof(ID3D11Texture2D),(void**)&buffer))) return -1;
    if (FAILED(device->CreateRenderTargetView(buffer,nullptr,&rtv))) return -2;
    float black[]={0,0,0,1};
    context->ClearRenderTargetView(rtv,black);
    if (FAILED(chain->Present(0,0))) return -3;
    D3D11_TEXTURE2D_DESC d;
    buffer->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=0;
    d.MiscFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&d,nullptr,&staging))) return -4;
    context->CopyResource(staging,buffer);
    D3D11_MAPPED_SUBRESOURCE data{};
    if (FAILED(context->Map(staging,0,D3D11_MAP_READ,0,&data))) return -5;
    int pixels=0;
    for (UINT y=0; y<d.Height; ++y) {
        auto row=(const unsigned*) ((const char*)data.pData+y*data.RowPitch);
        if (rgba) memcpy(rgba+y*d.Width*4,row,d.Width*4);
        for (UINT x=0; x<d.Width; ++x) if (row[x]&0xffffff) ++pixels;
    }
    context->Unmap(staging,0);
    staging->Release();
    rtv->Release();
    buffer->Release();
    return pixels;
}

extern "C" __declspec(dllexport) void finish() {
    chain->Release();
    context->Release();
    device->Release();
    DestroyWindow(window);
}
