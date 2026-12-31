#pragma once
#include "../common/moon.h"
#include "occlusion.h"

// A cursor-sized popup, never a monitor-sized window. Its visual stays at
// (0,0), so the compositor cannot show a new window origin with an old
// sprite offset. Moving the popup must never reorder the shell's windows.
class Overlay {
public:
    enum class Route { Live, Native, Other, Hidden, Unavailable, Failed };
private:
    static constexpr auto cls=L"Monocursor.2A.Surface";
    HWND window=nullptr;
    HMONITOR monitor=nullptr;
    UINT displayDpi=0;
    RECT bounds{};
    POINT last{};
    static constexpr UINT placement=SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOZORDER;
    Moon moon;
    MoonLayer layer;
    Occlusion occlusion;
    Occlusion::Hit cover=Occlusion::Hit::None;
    HCURSOR arrow=nullptr;
    bool shown=false;

    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
        switch(m) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: ValidateRect(w,nullptr); return 0;
        case WM_CLOSE: return 0;
        case WM_NCDESTROY:
            RemovePropW(w,L"NonRudeHWND");
            break;
        case WM_SYSCOMMAND:
            if ((a & 0xfff0)==SC_MINIMIZE) return 0;
            break;
        }
        return DefWindowProcW(w,m,a,b);
    }
    bool attach(HMONITOR display) {
        MONITORINFO info{};
        info.cbSize=sizeof info;
        if (!display || !GetMonitorInfoW(display,&info)) return false;
        const RECT r=info.rcMonitor;
        // Sample DPI with a hidden window entirely inside the destination
        // monitor. The visible crescent may straddle two different DPIs.
        const int cx=r.left+(r.right-r.left)/2;
        const int cy=r.top+(r.bottom-r.top)/2;
        if (!window) {
            constexpr DWORD style=WS_EX_NOREDIRECTIONBITMAP|WS_EX_LAYERED|WS_EX_TRANSPARENT|
                WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST;
            window=CreateWindowExW(style,cls,L"",WS_POPUP,cx,cy,1,1,
                nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if (!window || !SetPropW(window,L"NonRudeHWND",reinterpret_cast<HANDLE>(TRUE)) ||
                !SetLayeredWindowAttributes(window,RGB(0,0,0),255,LWA_ALPHA|LWA_COLORKEY))
                return false;
        } else {
            hide();
            if(!SetWindowPos(window,nullptr,cx,cy,1,1,placement)) return false;
        }
        UINT dpi=GetDpiForWindow(window);
        const int previous=moon.side;
        if (!dpi || !moon.load(dpi)) return false;
        if (!SetWindowPos(window,nullptr,0,0,moon.side,moon.side,placement|SWP_NOMOVE))
            return false;
        if ((!layer.ready() || moon.side!=previous) && FAILED(layer.init(window,moon)))
            return false;
        bool submitted=false;
        if (FAILED(layer.place({0,0},submitted))) return false;
        bounds=r;
        monitor=display;
        displayDpi=dpi;
        occlusion.reset();
        return true;
    }
public:
    static bool registerClass(HINSTANCE instance) {
        WNDCLASSW wc{};
        wc.lpfnWndProc=proc;
        wc.hInstance=instance;
        wc.lpszClassName=cls;
        return RegisterClassW(&wc)!=0;
    }
    bool prepare() {
        POINT p{};
        return GetCursorPos(&p) && attach(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST));
    }
    bool refreshArrow() { arrow=LoadCursorW(nullptr,IDC_ARROW); return arrow!=nullptr; }
    void invalidateDisplay() { monitor=nullptr; }
    HWND surfaceWindow() const { return window; }
    HWND matchedWindow() const { return occlusion.matchedWindow(); }
    Occlusion::Hit coverKind() const { return cover; }
    void hide() {
        if (shown) {
            ShowWindow(window,SW_HIDE);
            shown=false;
        }
    }
    void stop() {
        hide();
        layer.reset();
        if (window) DestroyWindow(window);
        window=nullptr;
        monitor=nullptr;
    }
    Route update(bool maintenance) {
        CURSORINFO ci{};
        ci.cbSize=sizeof ci;
        if (!GetCursorInfo(&ci)) {
            // Locked session or secure desktop: never try to enter it.
            hide();
            return Route::Unavailable;
        }
        if (maintenance && FAILED(layer.health())) return Route::Failed;
        if (!(ci.flags & CURSOR_SHOWING) || (ci.flags & CURSOR_SUPPRESSED) || !ci.hCursor) {
            hide();
            return Route::Hidden;
        }
        if (ci.hCursor!=arrow) {
            hide();
            return Route::Other;
        }
        const POINT p=ci.ptScreenPos;
        if (!monitor || !PtInRect(&bounds,p) ||
            (maintenance && GetDpiForWindow(window)!=displayDpi &&
             MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST)==monitor)) {
            auto display=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
            if (!attach(display)) return Route::Failed;
        }
        const POINT origin{p.x-moon.hot.x,p.y-moon.hot.y};
        cover=occlusion.check(window,{origin.x,origin.y,origin.x+moon.side,origin.y+moon.side});
        // Keep the old layer until the keeper confirms a visible replacement.
        if (cover!=Occlusion::Hit::None) return Route::Native;
        const bool reveal=!shown || (maintenance && (!IsWindowVisible(window) || IsIconic(window)));
        if (!reveal && origin.x==last.x && origin.y==last.y) return Route::Live;
        if (reveal && IsIconic(window)) ShowWindow(window,SW_SHOWNOACTIVATE);
        UINT flags=placement|SWP_NOSIZE|SWP_NOSENDCHANGING;
        if (reveal) flags|=SWP_SHOWWINDOW;
        if (!SetWindowPos(window,nullptr,origin.x,origin.y,0,0,flags)) return Route::Failed;
        last=origin;
        shown=true;
        return Route::Live;
    }
    ~Overlay() { stop(); }
};
