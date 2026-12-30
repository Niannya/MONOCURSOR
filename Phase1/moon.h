#pragma once
#include <d3d11.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;

// Resource 101 is our trusted, multi-size 32-bit BGRA CUR. Its AND mask follows
// the bitmap. CreateIconFromResourceEx expects the two hotspot words up front.
struct Moon {
    HCURSOR handle = nullptr;
    int side = 0;
    POINT hot{};
    std::vector<BYTE> pixels;

    Moon() = default;
    Moon(const Moon&) = delete;
    Moon& operator=(const Moon&) = delete;
    ~Moon() { if (handle) DestroyCursor(handle); }

    bool load(UINT dpi) {
        const int request = MulDiv(32, static_cast<int>(dpi), 96);
        const int n = request < 40 ? 32 : request < 56 ? 48 : 64;
        if (handle && n == side) return true;
        const auto module = GetModuleHandleW(nullptr);
        auto info = FindResourceW(module, MAKEINTRESOURCEW(101), RT_RCDATA);
        if (!info) return false;
        const auto len = SizeofResource(module, info);
        const auto data = static_cast<const BYTE*>(LockResource(LoadResource(module, info)));
        if (!data || len < 54 || data[2] != 2 || data[4] != 3) return false;
        const auto entry = data + 6 + (n / 16 - 2) * 16;
        DWORD bytes = 0, offset = 0;
        WORD x = 0, y = 0;
        std::memcpy(&x, entry + 4, 2);
        std::memcpy(&y, entry + 6, 2);
        std::memcpy(&bytes, entry + 8, 4);
        std::memcpy(&offset, entry + 12, 4);
        const DWORD stride = 4u * n;
        if (entry[0] != n || entry[1] != n || x >= n || y >= n || offset > len ||
            bytes > len-offset || bytes != 40u + (stride + 4u*((n+31)/32))*n) return false;
        auto dib = data + offset;
        BITMAPINFOHEADER hdr{};
        std::memcpy(&hdr, dib, sizeof hdr);
        if (hdr.biSize != 40 || hdr.biBitCount != 32 || hdr.biCompression != BI_RGB ||
            hdr.biWidth != n || hdr.biHeight != 2*n) return false;
        std::vector<BYTE> packed(bytes + 4);
        std::memcpy(packed.data(), entry+4, 4);
        std::memcpy(packed.data()+4, dib, bytes);
        HCURSOR cursor = CreateIconFromResourceEx(packed.data(), bytes+4, FALSE,
                                                  0x00030000, n, n, LR_DEFAULTCOLOR);
        if (!cursor) return false;
        if (handle) DestroyCursor(handle);
        handle = cursor;
        side = n;
        hot = {x, y};
        pixels.resize(stride * n);
        for (int row=0; row<n; ++row) {
            std::memcpy(&pixels[stride*row], dib+40+stride*(n-1-row), stride);
        }
        // Unseen pixels may contain nonzero RGB. DirectComposition needs
        // premultiplied alpha, unlike the straight-alpha CUR.
        for (size_t k=0; k<pixels.size(); k+=4) {
            for (size_t j=0; j<3; ++j)
                pixels[k+j] = static_cast<BYTE>((pixels[k+j]*pixels[k+3]+127)/255);
        }
        return true;
    }
};

// The surface is created only in modes 3/4. A move is one DirectComposition
// transaction; there is no CPU bitmap redraw or polling loop per frame.
class MoonLayer {
    ComPtr<ID3D11Device> gpu;
    ComPtr<IDCompositionDevice> device;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> sprite;
    ComPtr<IDCompositionSurface> surface;
    bool visible = false;
    POINT last{};

    HRESULT upload(const Moon& moon, ID3D11DeviceContext* dc) {
        const UINT n = static_cast<UINT>(moon.side);
        HRESULT hr = device->CreateSurface(n, n, DXGI_FORMAT_B8G8R8A8_UNORM,
                                           DXGI_ALPHA_MODE_PREMULTIPLIED, &surface);
        if (FAILED(hr)) return hr;
        POINT origin{};
        ComPtr<IDXGISurface> dest;
        hr = surface->BeginDraw(nullptr, IID_PPV_ARGS(&dest), &origin);
        if (FAILED(hr)) return hr;
        ComPtr<ID3D11Texture2D> texture;
        hr = dest.As(&texture);
        if (SUCCEEDED(hr)) {
            UINT x=static_cast<UINT>(origin.x), y=static_cast<UINT>(origin.y);
            D3D11_BOX rect{x,y,0,x+n,y+n,1};
            dc->UpdateSubresource(texture.Get(),0,&rect,moon.pixels.data(),n*4,0);
        }
        texture.Reset();
        dest.Reset();
        const HRESULT end = surface->EndDraw();
        if (FAILED(hr)) return hr;
        if (FAILED(end)) return end;
        return sprite->SetContent(surface.Get());
    }

public:
    bool ready() const { return sprite.Get() != nullptr; }
    void reset() {
        if (target && device) {
            target->SetRoot(nullptr);
            device->Commit();
        }
        visible = false;
        sprite.Reset();
        surface.Reset();
        target.Reset();
        device.Reset();
        gpu.Reset();
    }

    HRESULT init(HWND window, const Moon& moon) {
        reset();
        ComPtr<ID3D11DeviceContext> dc;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            &gpu, nullptr, &dc);
        if (FAILED(hr)) return hr;
        ComPtr<IDXGIDevice> dxgi;
        if (FAILED(hr=gpu.As(&dxgi))) return hr;
        if (FAILED(hr=DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&device)))) return hr;
        if (FAILED(hr=device->CreateTargetForHwnd(window, TRUE, &target))) return hr;
        if (FAILED(hr=device->CreateVisual(&sprite))) return hr;
        return upload(moon, dc.Get());
    }

    HRESULT hide() {
        if (!visible) return S_OK;
        visible = false;
        const HRESULT hr = target->SetRoot(nullptr);
        return FAILED(hr) ? hr : device->Commit();
    }

    HRESULT place(POINT p, bool& submitted) {
        submitted = false;
        if (visible && p.x == last.x && p.y == last.y) return S_OK;
        HRESULT hr = sprite->SetOffsetX(static_cast<float>(p.x));
        if (FAILED(hr)) return hr;
        if (FAILED(hr=sprite->SetOffsetY(static_cast<float>(p.y)))) return hr;
        if (!visible && FAILED(hr=target->SetRoot(sprite.Get()))) return hr;
        if (FAILED(hr=device->Commit())) return hr;
        last = p;
        visible = true;
        submitted = true;
        return S_OK;
    }
    HRESULT health() const { return gpu ? gpu->GetDeviceRemovedReason() : S_OK; }
};
