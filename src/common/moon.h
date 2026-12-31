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
    int art = 0;
    POINT hot{};
    std::vector<BYTE> pixels;

    Moon() = default;
    Moon(const Moon&) = delete;
    Moon& operator=(const Moon&) = delete;
    ~Moon() { if (handle) DestroyCursor(handle); }

    static int worldScale(const RECT& r) {
        const LONG w=(r.right-r.left)/640, h=(r.bottom-r.top)/352;
        const LONG k=w<h?w:h;
        return k<1 ? 1 : k>8 ? 8 : static_cast<int>(k);
    }
    bool load(UINT dpi,int resource=101,int factor=1,bool marker=false) {
        const int request = MulDiv(32, static_cast<int>(dpi), 96);
        const int n = request < 40 ? 32 : request < 56 ? 48 : 64;
        if (factor<1 || factor>8) return false;
        if (handle && n*factor == side && art==resource) return true;
        const auto module = GetModuleHandleW(nullptr);
        auto info = FindResourceW(module, MAKEINTRESOURCEW(resource), RT_RCDATA);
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
        const int size=n*factor;
        if(factor>1) {
            const int rowMask=((size+31)/32)*4;
            packed.assign(44+(4*size+rowMask)*size,0);
            x=static_cast<WORD>(x*factor);
            y=static_cast<WORD>(y*factor);
            hdr.biWidth=size; hdr.biHeight=2*size; hdr.biSizeImage=0;
            std::memcpy(packed.data(),&x,2);
            std::memcpy(packed.data()+2,&y,2);
            std::memcpy(packed.data()+4,&hdr,40);
            BYTE* plane=packed.data()+44;
            BYTE* mask=plane+4*size*size;
            for(int j=0;j<size;++j) for(int i=0;i<size;++i) {
                const auto src=dib+40+4*((j/factor)*n+i/factor);
                std::memcpy(plane+4*(j*size+i),src,4);
                if(!src[3]) mask[j*rowMask+i/8]|=static_cast<BYTE>(128>>(i%8));
            }
        }
        // Desktop: bake the same marker into the native AND/XOR planes and live frames.
        if(marker) {
            auto res=FindResourceW(module,MAKEINTRESOURCEW(105),RT_RCDATA);
            if(!res || SizeofResource(module,res)!=64*64*4 || n!=32) return false;
            auto tex=static_cast<const BYTE*>(LockResource(LoadResource(module,res)));
            if(!tex) return false;
            x=static_cast<WORD>(11*factor); y=static_cast<WORD>(12*factor);
            int tip=0;
            const int pitch=((size+31)/32)*4;
            auto plane=packed.data()+44, mask=plane+4*size*size;
            auto ink=[&](int a,int b) {
                // Inverse 45 degree rotation. The opening faces the NW diagonal.
                int u=32+(a+b)*4525/(1200*factor),v=32+(b-a)*4525/(1200*factor);
                return u>=0 && u<64 && v>=0 && v<64 && tex[4*(64*v+u)+3];
            };
            const int edge=(factor+1)/2;
            const DWORD tint=resource==102 ? 0xffffffA7u : resource==101 ? 0xff3dd7efu :
                             resource==103 ? 0xffff3856u : 0xffff98b7u;
            for(int j=-5*factor;j<=5*factor;++j) for(int i=-5*factor;i<=5*factor;++i) {
                bool fill=ink(i,j);
                if(!fill && !ink(i+edge,j+edge) && !ink(i-edge,j) && !ink(i+edge,j) && !ink(i,j-edge) && !ink(i,j+edge)) continue;
                if(i==j && i<tip) tip=i;
                const int col=x+i,row=size-1-y-j;
                const DWORD color=fill?tint:0xff242039u;
                std::memcpy(plane+4*(row*size+col),&color,4);
                mask[row*pitch+col/8]&=static_cast<BYTE>(~(128>>(col%8)));
            }
            if(!tip) return false;
            x=static_cast<WORD>(x+tip); y=static_cast<WORD>(y+tip);
            std::memcpy(packed.data(),&x,2); std::memcpy(packed.data()+2,&y,2);
        }
        HCURSOR cursor = CreateIconFromResourceEx(packed.data(),static_cast<DWORD>(packed.size()),FALSE,
                                                  0x00030000,size,size,LR_DEFAULTCOLOR);
        if (!cursor) return false;
        if (handle) DestroyCursor(handle);
        handle = cursor;
        side = size;
        art=resource;
        hot = {x, y};
        pixels.resize(4*size*size);
        for (int row=0; row<size; ++row) {
            std::memcpy(&pixels[4*size*row],packed.data()+44+4*size*(size-1-row),4*size);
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

// CursorLab moves the visual. Desktop moves a padded host and transforms
// cached frames about the hotspot. Neither path redraws the bitmap per move.
class MoonLayer {
    ComPtr<ID3D11Device> gpu;
    ComPtr<IDCompositionDevice> device;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> sprite;
    ComPtr<IDCompositionSurface> surface;
    ComPtr<IDCompositionSurface> frames[4];
    ComPtr<IDCompositionVisual> root, backdrop, trail;
    ComPtr<IDCompositionSurface> fx, trailSurface;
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
        for(auto& f:frames) f.Reset();
        if (target && device) {
            target->SetRoot(nullptr);
            device->Commit();
        }
        visible = false;
        root.Reset(); trail.Reset(); trailSurface.Reset(); backdrop.Reset(); fx.Reset();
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

    HRESULT cacheFrame(int i,const Moon& moon) {
        if(i==0) {
            frames[0]=surface;
            return sprite->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
        ComPtr<ID3D11DeviceContext> dc;
        gpu->GetImmediateContext(&dc);
        surface.Reset();
        HRESULT hr=upload(moon,dc.Get());
        if(SUCCEEDED(hr)) frames[i]=surface;
        return hr;
    }
    HRESULT selectFrame(int i) { return sprite->SetContent(frames[i].Get()); }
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
        if (!visible && FAILED(hr=target->SetRoot(root ? root.Get() : sprite.Get()))) return hr;
        if (FAILED(hr=device->Commit())) return hr;
        last = p;
        visible = true;
        submitted = true;
        return S_OK;
    }
    // Keep effects in world pixels, independent of the rotating foreground.
    HRESULT effects(int n,float zoom) {
        HRESULT hr=device->CreateVisual(&root);
        if(FAILED(hr) || FAILED(hr=device->CreateVisual(&backdrop)) ||
           FAILED(hr=device->CreateSurface(n,n,DXGI_FORMAT_B8G8R8A8_UNORM,
                  DXGI_ALPHA_MODE_PREMULTIPLIED,&fx)) ||
           FAILED(hr=backdrop->SetContent(fx.Get())) ||
           FAILED(hr=backdrop->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR)) ||
           FAILED(hr=backdrop->SetTransform(D2D_MATRIX_3X2_F{zoom,0,0,zoom,0,0})) ||
           FAILED(hr=root->AddVisual(backdrop.Get(),FALSE,nullptr))) return hr;
        if(FAILED(hr=device->CreateVisual(&trail)) ||
           FAILED(hr=device->CreateSurface(n,n,DXGI_FORMAT_B8G8R8A8_UNORM,
                  DXGI_ALPHA_MODE_PREMULTIPLIED,&trailSurface)) ||
           FAILED(hr=trail->SetContent(trailSurface.Get())) ||
           FAILED(hr=trail->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR)) ||
           FAILED(hr=trail->SetTransform(D2D_MATRIX_3X2_F{zoom,0,0,zoom,0,0})) ||
           FAILED(hr=root->AddVisual(trail.Get(),TRUE,backdrop.Get()))) return hr;
        return root->AddVisual(sprite.Get(),TRUE,trail.Get());
    }
    HRESULT offsetTrail(LONG x,LONG y,bool commit) {
        HRESULT hr=trail->SetOffsetX(static_cast<float>(x));
        if(FAILED(hr) || FAILED(hr=trail->SetOffsetY(static_cast<float>(y)))) return hr;
        return commit ? device->Commit() : S_OK;
    }
    HRESULT paint(const void* pixels,UINT n,bool particles=false) {
        auto dst=particles?trailSurface.Get():fx.Get();
        POINT at{};
        ComPtr<IDXGISurface> dest;
        HRESULT hr=dst->BeginDraw(nullptr,IID_PPV_ARGS(&dest),&at);
        if(FAILED(hr)) return hr;
        ComPtr<ID3D11Texture2D> tex;
        hr=dest.As(&tex);
        if(SUCCEEDED(hr)) {
            ComPtr<ID3D11DeviceContext> dc;
            gpu->GetImmediateContext(&dc);
            UINT x=static_cast<UINT>(at.x),y=static_cast<UINT>(at.y);
            D3D11_BOX rect{x,y,0,x+n,y+n,1};
            dc->UpdateSubresource(tex.Get(),0,&rect,pixels,n*4,0);
        }
        tex.Reset(); dest.Reset();
        HRESULT end=dst->EndDraw();
        return FAILED(hr)?hr:end;
    }
    HRESULT health() const { return gpu ? gpu->GetDeviceRemovedReason() : S_OK; }
    HRESULT pose(const D2D_MATRIX_3X2_F& transform) {
        const HRESULT hr=sprite->SetTransform(transform);
        return FAILED(hr) ? hr : device->Commit();
    }
};
