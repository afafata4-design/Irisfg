// IrisFG - flow-based frame generation overlay (Lossless Scaling style), D3D11, Windows 10 1903+
// Use: run the exe, focus your BORDERLESS-windowed game, press F9. F10 quits.
#include <unknwn.h>
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <cstdio>

using Microsoft::WRL::ComPtr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;
namespace wgd11 = winrt::Windows::Graphics::DirectX::Direct3D11;

struct CB { UINT w, h; float t; float pad; };

static void Check(HRESULT hr, const char* what) {
    if (FAILED(hr)) { printf("FAILED: %s (0x%08X)\n", what, (unsigned)hr); exit(1); }
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return DefWindowProcW(h, m, w, l);
}

static double Now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER n; QueryPerformanceCounter(&n);
    return double(n.QuadPart) * 1000.0 / double(f.QuadPart); // ms
}

int main() {
    SetProcessDPIAware();
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    puts("Focus your borderless game, then press F9. F10 quits.");
    while (!(GetAsyncKeyState(VK_F9) & 0x8000)) Sleep(30);
    HWND target = GetForegroundWindow();

    // ---- D3D11 device (default adapter = Iris Xe on most laptops)
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
    Check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                            nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "D3D11CreateDevice");

    // ---- Windows Graphics Capture
    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    wgc::GraphicsCaptureItem item{ nullptr };
    Check(interop->CreateForWindow(target, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)),
          "CreateForWindow");
    ComPtr<IDXGIDevice> dxgiDev; dev.As(&dxgiDev);
    winrt::com_ptr<::IInspectable> insp;
    Check(CreateDirect3D11DeviceFromDXGIDevice(dxgiDev.Get(), insp.put()), "CreateDirect3D11Device");
    auto rtDev = insp.as<wgd11::IDirect3DDevice>();
    auto sz = item.Size();
    UINT W = sz.Width, H = sz.Height;
    auto pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
        rtDev, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, sz);
    auto session = pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(false);
    session.StartCapture();

    // ---- Overlay window (topmost, click-through, no focus steal)
    RECT r; GetWindowRect(target, &r);
    WNDCLASSW wc{}; wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"IrisFG";
    RegisterClassW(&wc);
    HWND ov = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                              L"IrisFG", L"IrisFG", WS_POPUP, r.left, r.top, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    SetLayeredWindowAttributes(ov, 0, 255, LWA_ALPHA);
    ShowWindow(ov, SW_SHOWNOACTIVATE);

    ComPtr<IDXGIFactory2> fac; Check(CreateDXGIFactory1(IID_PPV_ARGS(&fac)), "factory");
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = W; sd.Height = H; sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    ComPtr<IDXGISwapChain1> sc;
    Check(fac->CreateSwapChainForHwnd(dev.Get(), ov, &sd, nullptr, nullptr, &sc), "swapchain");
    ComPtr<ID3D11Texture2D> back; sc->GetBuffer(0, IID_PPV_ARGS(&back));
    ComPtr<ID3D11RenderTargetView> rtv; dev->CreateRenderTargetView(back.Get(), nullptr, &rtv);

    // ---- Shaders (frame.hlsl must sit next to the exe)
    auto compile = [&](const char* entry, const char* prof) {
        ComPtr<ID3DBlob> b, e;
        if (FAILED(D3DCompileFromFile(L"frame.hlsl", nullptr, nullptr, entry, prof,
                                      D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e))) {
            if (e) puts((char*)e->GetBufferPointer());
            exit(1);
        }
        return b;
    };
    ComPtr<ID3D11ComputeShader> cs; ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps;
    { auto b = compile("CSMain", "cs_5_0"); dev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &cs); }
    { auto b = compile("VSMain", "vs_5_0"); dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs); }
    { auto b = compile("PSMain", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps); }

    // ---- Textures
    auto mk = [&](DXGI_FORMAT f, UINT w, UINT h, UINT bind) {
        D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
        d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = bind;
        ComPtr<ID3D11Texture2D> t; Check(dev->CreateTexture2D(&d, nullptr, &t), "CreateTexture2D"); return t;
    };
    UINT bw = (W + 15) / 16, bh = (H + 15) / 16;
    auto prev = mk(DXGI_FORMAT_B8G8R8A8_UNORM, W, H, D3D11_BIND_SHADER_RESOURCE);
    auto cur  = mk(DXGI_FORMAT_B8G8R8A8_UNORM, W, H, D3D11_BIND_SHADER_RESOURCE);
    auto mv   = mk(DXGI_FORMAT_R16G16_SINT, bw, bh, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
    ComPtr<ID3D11ShaderResourceView> prevSRV, curSRV, mvSRV; ComPtr<ID3D11UnorderedAccessView> mvUAV;
    dev->CreateShaderResourceView(prev.Get(), nullptr, &prevSRV);
    dev->CreateShaderResourceView(cur.Get(), nullptr, &curSRV);
    dev->CreateShaderResourceView(mv.Get(), nullptr, &mvSRV);
    dev->CreateUnorderedAccessView(mv.Get(), nullptr, &mvUAV);

    D3D11_SAMPLER_DESC sm{}; sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ComPtr<ID3D11SamplerState> samp; dev->CreateSamplerState(&sm, &samp);
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(CB); bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> cbuf; dev->CreateBuffer(&bd, nullptr, &cbuf);
    CB cb{ W, H, 0.5f, 0 }; ctx->UpdateSubresource(cbuf.Get(), 0, nullptr, &cb, 0, 0);

    D3D11_VIEWPORT vp{ 0, 0, (float)W, (float)H, 0, 1 };
    bool havePrev = false; double lastArrive = 0, interval = 16.7;

    // ---- Main loop
    while (!(GetAsyncKeyState(VK_F10) & 0x8000)) {
        MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        auto frame = pool.TryGetNextFrame();
        if (!frame) { Sleep(1); continue; }

        ComPtr<ID3D11Texture2D> src;
        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        access->GetInterface(IID_PPV_ARGS(&src));
        D3D11_TEXTURE2D_DESC sdsc; src->GetDesc(&sdsc);
        if (sdsc.Width != W || sdsc.Height != H) continue; // window resized: restart the tool

        double now = Now();
        if (lastArrive > 0) interval = interval * 0.9 + (now - lastArrive) * 0.1; // smoothed frame time
        lastArrive = now;

        ctx->CopyResource(prev.Get(), cur.Get());
        ctx->CopyResource(cur.Get(), src.Get());
        if (!havePrev) { ctx->CopyResource(prev.Get(), cur.Get()); havePrev = true; }

        // 1) motion estimation
        ID3D11ShaderResourceView* csSrv[2] = { prevSRV.Get(), curSRV.Get() };
        ctx->CSSetShader(cs.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, cbuf.GetAddressOf());
        ctx->CSSetShaderResources(0, 2, csSrv);
        ctx->CSSetUnorderedAccessViews(0, 1, mvUAV.GetAddressOf(), nullptr);
        ctx->Dispatch((bw + 7) / 8, (bh + 7) / 8, 1);
        ID3D11UnorderedAccessView* nullUav = nullptr;
        ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
        ID3D11ShaderResourceView* nullSrv[3] = {};
        ctx->CSSetShaderResources(0, 2, nullSrv);

        // 2) draw interpolated frame (t = 0.5) and present it right away
        ID3D11ShaderResourceView* psSrv[3] = { prevSRV.Get(), curSRV.Get(), mvSRV.Get() };
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        ctx->RSSetViewports(1, &vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vs.Get(), nullptr, 0);
        ctx->PSSetShader(ps.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, cbuf.GetAddressOf());
        ctx->PSSetSamplers(0, 1, samp.GetAddressOf());
        ctx->PSSetShaderResources(0, 3, psSrv);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 3, nullSrv);
        sc->Present(0, DXGI_PRESENT_ALLOW_TEARING);
        double genShown = Now();

        // 3) wait half a frame, then show the real frame (simple pacing: spin-wait)
        while (Now() - genShown < interval * 0.5) { YieldProcessor(); }
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        ctx->CopyResource(back.Get(), cur.Get());
        sc->Present(0, DXGI_PRESENT_ALLOW_TEARING);
    }
    session.Close(); pool.Close();
    return 0;
}
