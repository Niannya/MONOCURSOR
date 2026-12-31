#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include "../common/moon.h"
#include "measure.h"

namespace {
constexpr auto appName = L"MONOCURSOR  /  光标对比台";
constexpr auto className = L"MonoCursor.Phase1.Lab";
constexpr COLORREF bg=RGB(12,19,32), panel=RGB(25,37,56), ink=RGB(238,244,250);
constexpr COLORREF sub=RGB(168,186,207), cyan=RGB(103,235,226), accent=RGB(255,186,111);
constexpr UINT_PTR tickId=1;
constexpr const wchar_t* names[]={L"系统箭头",L"原生月牙",L"实时月牙",L"上下同屏"};
constexpr const wchar_t* tips[]={
    L"当前系统的普通选择指针。移动鼠标，观察空载基线。",
    L"Windows 直接显示月牙。与模式 3 使用同一贴图和点击位置。",
    L"只在下方隐藏原生光标，月牙由 DirectComposition 定位。",
    L"上方原生，下方实时。水平来回移动，对比两个月牙的横向错位。"
};

struct Fonts {
    HFONT text=nullptr, bold=nullptr, caption=nullptr, number=nullptr;
    void clear() {
        for (auto f:{text,bold,caption,number}) if(f) DeleteObject(f);
    }
    void init(UINT dpi) {
        clear();
        auto make=[&](int size, int weight, const wchar_t* face){
            return CreateFontW(-MulDiv(size,static_cast<int>(dpi),96),0,0,0,weight,FALSE,FALSE,FALSE,
                DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
                DEFAULT_PITCH,face);
        };
        text=make(14,FW_NORMAL,L"Microsoft YaHei UI");
        bold=make(16,FW_BOLD,L"Microsoft YaHei UI");
        caption=make(12,FW_NORMAL,L"Microsoft YaHei UI");
        number=make(17,FW_SEMIBOLD,L"Segoe UI");
    }
    ~Fonts() { clear(); }
};
static void fill(HDC dc, RECT box,COLORREF color) {
    SetDCBrushColor(dc,color);
    FillRect(dc,&box,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
static void line(HDC dc, int x,int y,int x2,int y2,COLORREF color) {
    SetDCPenColor(dc,color);
    MoveToEx(dc,x,y,nullptr);
    LineTo(dc,x2,y2);
}
static void label(HDC dc,HFONT font,RECT box,const wchar_t* str,COLORREF color,UINT align=DT_LEFT) {
    auto old=SelectObject(dc,font);
    SetTextColor(dc,color);
    DrawTextW(dc,str,-1,&box,align|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    SelectObject(dc,old);
}

class Lab {
    HWND wnd=nullptr;
    HCURSOR arrow=nullptr;
    UINT dpi=96;
    int width=0, height=0, mode=0;
    bool active=false, tracking=false, over=false;
    RECT arena{}, cards[4]{};
    Fonts fonts;
    Moon moon;
    MoonLayer layer;
    Meter meter;
    std::wstring notice;
    int px(int n) const { return MulDiv(n,static_cast<int>(dpi),96); }
    int gap() const { return px(64); }
    int margin() const { return px(20); }
    void layout() {
        RECT box{};
        GetClientRect(wnd,&box);
        width=box.right; height=box.bottom;
        const int left=margin(), stride=(width-2*left+px(8))/4;
        for(int i=0; i<4; ++i) {
            cards[i]={left+i*stride,px(53),left+(i+1)*stride-px(8),px(126)};
        }
        arena={left,px(162),width-left,height-px(104)};
    }
    void invalidate() { InvalidateRect(wnd,nullptr,FALSE); }
    void footer() {
        RECT r{0,arena.bottom,width,height};
        InvalidateRect(wnd,&r,FALSE);
    }
    void abortRound() {
        if(meter.active()) {
            meter.cancel();
            notice=L"本轮已取消。请让光标留在测试区内，再按空格。";
            footer();
        }
    }
    void deactivateLayer() {
        if (over) SetCursor(arrow);
        over=false;
        layer.hide();
        abortRound();
    }
    void fallback(HRESULT hr) {
        SetCursor(arrow);
        over=false;
        mode=1;
        layer.reset();
        meter.reset();
        wchar_t msg[128]{};
        swprintf_s(msg,L"DirectComposition 不可用 (0x%08X)，已退回原生月牙。",static_cast<unsigned>(hr));
        notice=msg;
        invalidate();
    }

    // WM_MOUSEMOVE is only a wake-up. Query the most recent point, rather
    // than animating towards an older point from the message queue.
    void pointer(bool isMove) {
        if (!active || IsIconic(wnd)) return;
        POINT p{};
        if (!GetCursorPos(&p)) return;
        if (!isMove && WindowFromPoint(p)!=wnd) return;
        if (!ScreenToClient(wnd,&p)) return;
        if (!PtInRect(&arena,p)) {
            if(over) deactivateLayer();
            if(p.x>=0 && p.x<width && p.y>=0 && p.y<height) SetCursor(arrow);
            return;
        }
        over=true;
        if(isMove) meter.move();
        if (mode>=2) {
            const POINT pos{p.x-moon.hot.x,p.y-moon.hot.y+(mode==3 ? gap():0)};
            bool submitted=false;
            const HRESULT hr=layer.place(pos,submitted);
            if (FAILED(hr)) { fallback(hr); SetCursor(moon.handle); return; }
            if (submitted) meter.submit();
        }
        const auto desired=mode==0 ? arrow : mode==2 ? nullptr : moon.handle;
        if (GetCursor()!=desired) SetCursor(desired);
    }
    void change(int next,bool reload=false) {
        if(!reload && next==mode) return;
        deactivateLayer();
        mode=next;
        notice.clear();
        if(mode<2) layer.reset();
        else if(reload || !layer.ready()) {
            HRESULT hr=layer.init(wnd,moon);
            if(FAILED(hr)) { fallback(hr); pointer(false); return; }
        }
        meter.reset();
        pointer(false);
        invalidate();
    }
    void record() {
        if(meter.active()) { abortRound(); return; }
        pointer(false);
        if(!over) notice=L"请先把鼠标移入测试区，再按空格。";
        else {
            notice.clear();
            meter.start();
            SetTimer(wnd,tickId,1000,nullptr);
        }
        footer();
    }
    void timer() {
        if(IsIconic(wnd)) return;
        const auto hr=layer.health();
        if(FAILED(hr)) { fallback(hr); pointer(false); return; }
        if(meter.tick(mode,dpi,mode==0 ? 0 : moon.side)) {
            notice=L"已记录第 "+std::to_wstring(meter.history.size())+L" 轮。上方卡片显示该模式最近一次均值。";
            invalidate();
        } else footer();
    }
    void save() {
        if(meter.active()) return;
        if(meter.history.empty()) {
            notice=L"尚未记录。鼠标移入测试区，按空格采集 15 秒。";
            footer();
            return;
        }
        deactivateLayer();
        meter.save(wnd);
        pointer(false);
    }
    void drawCard(HDC dc,int i) const {
        const RECT c=cards[i];
        const bool selected=mode==i;
        const COLORREF tone=selected ? cyan : ink;
        fill(dc,c,selected ? RGB(20,59,67) : panel);
        if(selected) fill(dc,{c.left,c.top,c.right,c.top+px(2)},cyan);
        wchar_t buf[110]{};
        swprintf_s(buf,L"%d   %s",i+1,names[i]);
        const int x=c.left+px(13);
        label(dc,fonts.bold,{x,c.top+px(5),c.right-px(3),c.top+px(39)},buf,tone);
        const auto& r=meter.latest[i];
        if (r.duration>0)
            swprintf_s(buf,L"%.2f%%   /   %.1f MiB",r.cpu,r.ws);
        else wcscpy_s(buf,L"未采集");
        label(dc,fonts.caption,{x,c.top+px(37),c.right-px(3),c.bottom-px(6)},buf,sub);
    }
    void drawArena(HDC dc) const {
        const int mid=width/2, y=(arena.top+arena.bottom)/2;
        fill(dc,arena,RGB(6,12,24));
        fill(dc,{mid,arena.top,arena.right,arena.bottom},RGB(233,239,243));
        const int step=px(32);
        auto clip=IntersectClipRect(dc,arena.left,arena.top,arena.right,arena.bottom);
        if(clip==NULLREGION) return;
        auto old=SelectObject(dc,GetStockObject(DC_PEN));
        auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        for (int side=0; side<2; ++side) {
            int l=side ? mid : arena.left, r=side ? arena.right : mid;
            auto grid=side ? RGB(214,224,231) : RGB(20,32,49);
            auto axis=side ? RGB(162,178,193) : RGB(53,76,99);
            auto target=side ? RGB(23,100,115) : RGB(108,209,201);
            const int center=(l+r)/2;
            for(int col=mid+(side ? step : -step); col>l && col<r; col+=side ? step : -step)
                line(dc,col,arena.top,col,arena.bottom,grid);
            for(int row=y;row>arena.top;row-=step)line(dc,l,row,r,row,grid);
            for(int row=y+step;row<arena.bottom;row+=step)line(dc,l,row,r,row,grid);
            int a=mode==3 ? y-gap()/2 : y;
            for(int k=0;k<(mode==3?2:1);++k) {
                int cy=a+k*gap();
                line(dc,l,cy,r,cy,axis);
                for(int x=mid+(side?1:-1)*step/2; x>l && x<r; x+=side?step:-step)
                    line(dc,x,cy-px(4),x,cy+px(5),axis);
                int radius=px(16);
                SetDCPenColor(dc,target);
                Ellipse(dc,center-radius,cy-radius,center+radius+1,cy+radius+1);
                line(dc,center,cy-px(23),center,cy+px(24),target);
                line(dc,center-px(23),cy,center+px(24),cy,target);
                if(mode==3 && !side)
                    label(dc,fonts.caption,{l+px(12),cy-px(24),l+px(96),cy-px(4)},
                          k ? L"实时" : L"原生",target);
            }
            label(dc,fonts.caption,{l+px(12),arena.top+px(5),r,arena.top+px(29)},
                side?L"LIGHT   /   浅色":L"DARK   /   深色",side?RGB(78,100,120):sub);
        }
        SelectObject(dc,brush);
        SelectObject(dc,old);
    }
    void drawFooter(HDC dc) const {
        const int y=arena.bottom, x=margin(), w=(width-2*x)/4;
        const wchar_t* fields[]={L"进程 CPU",L"工作集",L"移动消息 / 秒",L"位置提交 / 秒"};
        const auto& r=meter.recent;
        for(int i=0;i<4;i++) {
            wchar_t b[64]{};
            if(r.duration==0 || (i==3 && mode<2)) wcscpy_s(b,L"—");
            else if(i==0) swprintf_s(b,L"%.3f %%",r.cpu);
            else if(i==1) swprintf_s(b,L"%.1f MiB",r.ws);
            else swprintf_s(b,L"%.0f",i==2?r.moves:r.commits);
            int col=x+i*w;
            label(dc,fonts.caption,{col,y+px(6),col+w,y+px(29)},fields[i],sub);
            label(dc,fonts.number,{col,y+px(27),col+w,y+px(56)},b,ink);
        }
        fill(dc,{x,y+px(62),width-x,y+px(63)},panel);
        wchar_t b[128]{};
        if(meter.active())
            swprintf_s(b,L"采集中    %02d s    /    光标留在测试区，按空格取消",meter.left);
        else if(!notice.empty()) swprintf_s(b,L"%s",notice.c_str());
        else swprintf_s(b,L"空格采集 15 秒    /    S 导出 CSV    /    Esc 退出");
        label(dc,fonts.text,{x,y+px(66),width-x-px(134),height-px(5)},b,meter.active()?accent:cyan);
        swprintf_s(b,L"%d px   ·   %u DPI",moon.side,dpi);
        label(dc,fonts.caption,{width-x-px(132),y+px(66),width-x,height-px(5)},b,sub,DT_RIGHT);
    }
    void paint() const {
        PAINTSTRUCT ps{};
        const HDC out=BeginPaint(wnd,&ps);
        const auto r=ps.rcPaint;
        int w=r.right-r.left, h=r.bottom-r.top;
        if(w>0 && h>0) {
            HDC dc=CreateCompatibleDC(out);
            HBITMAP bitmap=CreateCompatibleBitmap(out,w,h);
            auto old=SelectObject(dc,bitmap);
            SetViewportOrgEx(dc,-r.left,-r.top,nullptr);
            SetBkMode(dc,TRANSPARENT);
            fill(dc,r,bg);
            if(r.top<arena.top) {
                label(dc,fonts.number,{margin(),0,width/2,px(53)},L"MONOCURSOR    /    01",cyan);
                label(dc,fonts.caption,{width/3,0,width-margin(),px(53)},
                    L"1 – 4  切换     ·     最近均值：CPU / 工作集",sub,DT_RIGHT);
                for(int i=0;i<4;i++) drawCard(dc,i);
                label(dc,fonts.text,{margin(),px(127),width-margin(),arena.top},tips[mode],ink);
            }
            if(r.bottom>arena.bottom) drawFooter(dc);
            if(r.top<arena.bottom && r.bottom>arena.top) {
                int saved=SaveDC(dc);
                drawArena(dc);
                RestoreDC(dc,saved);
            }
            BitBlt(out,r.left,r.top,w,h,dc,r.left,r.top,SRCCOPY);
            SelectObject(dc,old);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        EndPaint(wnd,&ps);
    }

public:
    LRESULT message(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
        switch(msg) {
        case WM_CREATE:
            wnd=h;
            arrow=LoadCursorW(nullptr,IDC_ARROW);
            dpi=GetDpiForWindow(h);
            if(!moon.load(dpi)) return -1;
            fonts.init(dpi);
            layout();
            meter.reset();
            if(!SetTimer(h,tickId,1000,nullptr))return -1;
            return 0;
        case WM_GETMINMAXINFO: {
            const int d=static_cast<int>(GetDpiForWindow(h));
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={MulDiv(700,d,96),MulDiv(454,d,96)};
            return 0;
        }
        case WM_DPICHANGED: {
            deactivateLayer();
            dpi=LOWORD(wp);
            fonts.init(dpi);
            if(!moon.load(dpi)) { DestroyWindow(h); return 0; }
            change(mode,true);
            const auto& r=*reinterpret_cast<RECT*>(lp);
            SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER);
            return 0;
        }
        case WM_SIZE:
            if(!wnd) break;
            deactivateLayer();
            if(wp!=SIZE_MINIMIZED) {
                layout();
                meter.reset();
                invalidate();
                pointer(false);
            }
            return 0;
        case WM_ACTIVATE:
            active=LOWORD(wp)!=WA_INACTIVE;
            if(!active) deactivateLayer();
            else pointer(false);
            break;
        case WM_SETCURSOR:
            if(LOWORD(lp)==HTCLIENT) {
                if(active) {
                    // Mouse moves are handled once, below. A null class cursor
                    // prevents Windows from replacing it on each move.
                    if(HIWORD(lp)!=WM_MOUSEMOVE || !tracking) pointer(false);
                } else SetCursor(arrow);
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            if(!tracking) {
                TRACKMOUSEEVENT e{sizeof(e),TME_LEAVE,h,0};
                tracking=TrackMouseEvent(&e)!=FALSE;
            }
            pointer(true);
            return 0;
        case WM_MOUSELEAVE:
            tracking=false;
            deactivateLayer();
            return 0;
        case WM_LBUTTONDOWN: {
            const POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            for(int i=0;i<4;i++) if(PtInRect(&cards[i],p)) change(i);
            return 0;
        }
        case WM_KEYDOWN:
            if(lp & (1LL<<30)) return 0;
            if(wp>='1' && wp<='4') change(static_cast<int>(wp-'1'));
            else if(wp>=VK_NUMPAD1 && wp<=VK_NUMPAD4) change(static_cast<int>(wp-VK_NUMPAD1));
            else if(wp==VK_ESCAPE) DestroyWindow(h);
            else if(wp==VK_SPACE) record();
            else if(wp=='S') save();
            return 0;
        case WM_TIMER:
            if(wp==tickId) timer();
            return 0;
        case WM_PAINT: paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY:
            KillTimer(h,tickId);
            SetCursor(arrow);
            layer.reset();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(h,msg,wp,lp);
    }
};
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCCREATE) {
        auto args=reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(args->lpCreateParams));
    }
    auto app=reinterpret_cast<Lab*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    return app ? app->message(h,msg,wp,lp) : DefWindowProcW(h,msg,wp,lp);
}
int run(HINSTANCE instance,int show) {
    Lab app;
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.lpfnWndProc=proc;
    wc.hInstance=instance;
    wc.lpszClassName=className;
    wc.hCursor=nullptr;
    wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    if(!RegisterClassExW(&wc)) return 1;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    int dpi=static_cast<int>(GetDpiForSystem());
    int ww=work.right-work.left, wh=work.bottom-work.top;
    int w=std::min(MulDiv(1000,dpi,96),ww-24), h=std::min(MulDiv(690,dpi,96),wh-24);
    auto window=CreateWindowExW(0,className,appName,WS_OVERLAPPEDWINDOW,
        work.left+(ww-w)/2,work.top+(wh-h)/2,w,h,nullptr,nullptr,instance,&app);
    if(!window) {
        MessageBoxW(nullptr,L"窗口或月牙资源初始化失败。",appName,MB_ICONERROR);
        return 2;
    }
    ShowWindow(window,show);
    UpdateWindow(window);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    const HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(hr)) return 3;
    int code=run(instance,show);
    CoUninitialize();
    return code;
}
