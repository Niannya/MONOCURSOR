#pragma once
#include <dwmapi.h>
#include <vector>
#include "shell_probe.h"

// A topmost window can still be behind another topmost window. Cache
// rectangles at maintenance cadence, not at the mouse's polling rate.
class Occlusion {
public:
    enum class Hit { None, Taskbar, Window, Shell, Settling };
private:
    struct Candidate {
        HWND window;
        RECT bounds;
        Hit kind;
        bool checked=false;
        bool cloaked=false;
    };
    std::vector<Candidate> areas;
    HWND matched=nullptr;
    shellprobe::Detector shell;
    HWND shellHit=nullptr;
    RECT shellBounds{};
    ULONGLONG refreshAt=0, resumeAt=0;

    void add(HWND w, Hit kind) {
        RECT r{};
        if (!IsWindowVisible(w) || IsIconic(w) || !GetWindowRect(w,&r) || IsRectEmpty(&r))
            return;
        if (GetWindowLongPtrW(w,GWL_EXSTYLE) & WS_EX_LAYERED) {
            BYTE alpha=255;
            DWORD flags=0;
            if (GetLayeredWindowAttributes(w,nullptr,&alpha,&flags) &&
                (flags & LWA_ALPHA) && !alpha) return;
        }
        areas.push_back({w,r,kind});
    }
    void snapshot(HWND surface) {
        areas.clear();
        // Shell surfaces can occupy a different band; include the taskbars
        // even if not returned as ordinary peers in the Z-order walk.
        if (HWND bar=FindWindowW(L"Shell_TrayWnd",nullptr)) add(bar,Hit::Taskbar);
        HWND bar=nullptr;
        for (unsigned i=0;i<16;++i) {
            bar=FindWindowExW(nullptr,bar,L"Shell_SecondaryTrayWnd",nullptr);
            if (!bar) break;
            add(bar,Hit::Taskbar);
        }
        // Bound the walk: a peer can disappear or be reordered mid-snapshot.
        HWND w=surface;
        for (unsigned i=0;i<128;++i) {
            w=GetWindow(w,GW_HWNDPREV);
            if (!w || w==surface) break;
            add(w,Hit::Window);
        }
    }
public:
    void reset() { refreshAt=resumeAt=0; areas.clear(); matched=shellHit=nullptr; }
    HWND matchedWindow() const { return matched; }
    Hit check(HWND surface, RECT sprite,POINT point) {
        matched=nullptr;
        const ULONGLONG now=GetTickCount64();
        if (now>=refreshAt) {
            snapshot(surface);
            // A shell flyout need not be a peer of our topmost window.
            // Do not require foreground activation: a toast may never take it.
            HWND target=shellprobe::at(point,surface).window;
            shellHit=shell.host(target) && GetWindowRect(target,&shellBounds) ? target : nullptr;
            refreshAt=now+40;
        }
        // Latch the native cursor briefly over a boundary. Only the release
        // is delayed, never the initial handoff or the pointer position.
        if (resumeAt) InflateRect(&sprite,4,4);
        for (auto& area:areas) {
            RECT overlap{};
            if (!IntersectRect(&overlap,&sprite,&area.bounds)) continue;
            if (!area.checked) {
                DWORD flags=0;
                area.cloaked=SUCCEEDED(DwmGetWindowAttribute(area.window,DWMWA_CLOAKED,
                    &flags,sizeof flags)) && flags!=0;
                area.checked=true;
            }
            if (area.cloaked) continue;
            matched=area.window;
            resumeAt=now+120;
            return area.kind;
        }
        if(shellHit && PtInRect(&shellBounds,point)) {
            matched=shellHit;
            resumeAt=now+120;
            return Hit::Shell;
        }
        if (now<resumeAt) return Hit::Settling;
        resumeAt=0;
        return Hit::None;
    }
};
