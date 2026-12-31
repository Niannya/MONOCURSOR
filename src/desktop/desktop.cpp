#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define OEMRESOURCE
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <iterator>
#include "guard.h"
#include "overlay.h"
#include "diagnostics.h"

namespace {
constexpr auto title=L"MONOCURSOR";
constexpr auto ownerClass=L"Monocursor.2A.Controller";
constexpr auto mutexName=L"Local\\Niannya.Monocursor.2A";
constexpr UINT trayMessage=WM_APP+41;
constexpr UINT_PTR heartbeat=1, refresh=2, diagnosis=3, animation=4;
constexpr int toggleKey=1, exitKey=2;
enum MenuCommand : UINT { ChooseLive=101, ChooseNative, Inspect, StopTrace, OpenLogs, Toggle, Quit, Motion, Effects, Ignite, Hover };

// Exclude the Windows shell and ordinary maximized windows. A borderless
// foreground app covering the monitor gets its normal system cursor back.
bool fullscreen() {
    HWND w=GetForegroundWindow();
    // A maximized frameless editor on a desktop with an auto-hidden taskbar
    // can cover the monitor too. Do not arm/disarm the guard on every reveal.
    if (!w || w==GetShellWindow() || w==GetDesktopWindow() || IsIconic(w) || IsZoomed(w))
        return false;
    wchar_t name[96]{};
    GetClassNameW(w,name,static_cast<int>(std::size(name)));
    if (!_wcsicmp(name,L"Progman") || !_wcsicmp(name,L"WorkerW") ||
        !_wcsicmp(name,L"Shell_TrayWnd") || !_wcsicmp(name,L"Shell_SecondaryTrayWnd")) return false;
    RECT r{};
    MONITORINFO info{};
    info.cbSize=sizeof info;
    if (!GetWindowRect(w,&r) || !GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&info))
        return false;
    const auto& display=info.rcMonitor;
    return r.left<=display.left && r.top<=display.top &&
           r.right>=display.right && r.bottom>=display.bottom;
}

class Desktop {
    HWND wnd=nullptr;
    keeper::Controller guard;
    Overlay overlay;
    HICON icon=nullptr;
    UINT taskbarCreated=0;
    bool tray=false, listening=false, suspended=false, locked=false;
    bool automatic=false, closing=false, popup=false, changing=false;
    bool toggleRegistered=false, quitRegistered=false, notifications=false;
    Mode preferred=Mode::Live, actual=Mode::Paused;
    // Temporary coverage does not change the user's choice or tear down D3D.
    bool enabled=true, nativeCover=false;
    bool ticking=false;
    Overlay::Route lastRoute=Overlay::Route::Unavailable;
    SilentTrace trace;

    const wchar_t* status() const {
        if (!enabled) return L"已暂停";
        if (locked || suspended) return L"会话暂停";
        if (automatic) return L"全屏暂停";
        return preferred==Mode::Native ? L"原生月牙" : L"实时月牙";
    }
    bool notify(const wchar_t* note=nullptr) {
        NOTIFYICONDATAW n{};
        n.cbSize=sizeof n;
        n.hWnd=wnd;
        n.uID=1;
        n.uCallbackMessage=trayMessage;
        n.hIcon=icon ? icon : LoadIconW(nullptr,IDI_APPLICATION);
        n.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
        swprintf_s(n.szTip,L"MONOCURSOR · %s\n左键暂停 / 继续，右键菜单",status());
        if (note) {
            n.uFlags|=NIF_INFO;
            n.dwInfoFlags=NIIF_INFO|NIIF_NOSOUND;
            wcscpy_s(n.szInfoTitle,title);
            wcsncpy_s(n.szInfo,note,_TRUNCATE);
        }
        bool ok=Shell_NotifyIconW(tray ? NIM_MODIFY : NIM_ADD,&n)!=FALSE;
        if(ok) tray=true;
        return ok;
    }
    void removeTray() {
        NOTIFYICONDATAW n{};
        n.cbSize=sizeof n;
        n.hWnd=wnd;
        n.uID=1;
        if(tray) Shell_NotifyIconW(NIM_DELETE,&n);
        tray=false;
        if(icon) DestroyIcon(icon);
        icon=nullptr;
    }
    bool input(bool on) {
        if (on==listening) return true;
        // Motion always uses the system position. Only optional click
        // feedback needs button transitions, never accumulated raw deltas.
        const DWORD flags=on ? RIDEV_INPUTSINK : RIDEV_REMOVE;
        RAWINPUTDEVICE mouse{1,2,flags,on ? wnd : nullptr};
        if(!RegisterRawInputDevices(&mouse,1,sizeof mouse)) return false;
        listening=on;
        return true;
    }
    void stopRendering() {
        KillTimer(wnd,refresh);
        KillTimer(wnd,animation);
        ticking=false;
        input(false);
        overlay.stop();
        nativeCover=false;
    }
    void failClosed() {
        if(closing) return;
        closing=true;
        guard.close();
        stopRendering();
        trace.stop(L"controller-error");
        if(tray) notify(L"恢复进程没有响应，已停止桌面月牙。");
        PostMessageW(wnd,WM_CLOSE,0,0);
    }
    void apply(bool force=false) {
        if (closing || changing) return;
        const Mode desired=(!enabled || suspended || locked || automatic) ? Mode::Paused : preferred;
        if (desired==actual && !force) { notify(); return; }
        changing=true;
        if (actual!=Mode::Paused && !guard.set(Mode::Paused)) { failClosed(); return; }
        actual=Mode::Paused;
        stopRendering();
        Mode next=desired;
        const wchar_t* note=nullptr;
        if (next==Mode::Live) {
            if(!overlay.prepare() || !input(true) || !SetTimer(wnd,refresh,40,nullptr)) {
                stopRendering();
                preferred=next=Mode::Native;
                note=L"实时图层初始化失败，已改用原生月牙。";
            }
        }
        if (next!=Mode::Paused && !guard.set(next)) { failClosed(); return; }
        actual=next;
        changing=false;
        if(actual==Mode::Paused) trace.stop(locked ? L"lock" : suspended ? L"suspend" :
            automatic ? L"fullscreen" : L"pause");
        if(actual==Mode::Live) {
            if (!overlay.refreshArrow()) { failClosed(); return; }
            overlay.motion.returnToWorld();
            follow(true);
        }
        if(trace.active()) trace.sample(actual,lastRoute,overlay,nativeCover);
        if (!closing) notify(note);
    }
    void follow(bool maintenance=false,bool frame=false) {
        if(closing || changing || actual!=Mode::Live) return;
        lastRoute=overlay.update(maintenance,frame);
        if(overlay.animating() && !ticking) {
            ticking=SetTimer(wnd,animation,15,nullptr)!=0;
            if(!ticking) overlay.motion.reset();
        }
        if(lastRoute==Overlay::Route::Failed) {
            if(trace.active()) trace.sample(actual,lastRoute,overlay,nativeCover);
            preferred=Mode::Native;
            apply();
            if (!closing) notify(L"实时图层不可用，已切换到原生月牙。");
            return;
        }
        // Special shapes and hidden pointers belong to the active app.
        // Re-evaluate the handoff only when the normal arrow comes back.
        if(lastRoute!=Overlay::Route::Live && lastRoute!=Overlay::Route::Native) return;
        const bool covered=lastRoute==Overlay::Route::Native;
        if(covered==nativeCover) return;
        changing=true;
        if(trace.active()) trace.beginSwap();
        if(!guard.set(covered ? Mode::Native : Mode::Live) || !overlay.refreshArrow()) {
            if(trace.active()) trace.endSwap(covered,false,lastRoute,overlay);
            failClosed();
            return;
        }
        nativeCover=covered;
        if(covered) overlay.hide();
        changing=false;
        if(trace.active()) trace.endSwap(covered,true,lastRoute,overlay);
    }
    void inspect() {
        if(actual==Mode::Paused || changing) return;
        trace.start(wnd,diagnosis);
        trace.sample(actual,lastRoute,overlay,nativeCover);
    }
    void clickFeedback(HRAWINPUT packet) {
        if(popup || closing || changing || actual!=Mode::Live || nativeCover || !overlay.acceptsClick()) return;
        RAWINPUT data{};
        UINT size=sizeof data;
        if(GetRawInputData(packet,RID_INPUT,&data,&size,sizeof(RAWINPUTHEADER))==UINT(-1) ||
           data.header.dwType!=RIM_TYPEMOUSE) return;
        const auto buttons=data.data.mouse.usButtonFlags;
        if(!(buttons&(RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_LEFT_BUTTON_UP))) return;
        overlay.motion.click((buttons&RI_MOUSE_LEFT_BUTTON_UP)==0);
        follow(false,true);
    }
    void toggle() {
        enabled=!enabled;
        automatic=enabled && !suspended && !locked && fullscreen();
        apply();
    }
    void onHeartbeat() {
        if(closing || changing) return;
        if(!guard.pulse()) { failClosed(); return; }
        if(popup || locked || suspended || !enabled) return;
        bool pause=fullscreen();
        if (pause!=automatic) { automatic=pause; apply(); }
    }
    void menu() {
        if(popup || closing) return;
        HMENU m=CreatePopupMenu();
        if(!m) return;
        popup=true;
        std::wstring text=L"MONOCURSOR   /   ";
        text+=status();
        AppendMenuW(m,MF_GRAYED|MF_STRING,0,text.c_str());
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        AppendMenuW(m,MF_STRING,ChooseLive,L"实时月牙   ·   DirectComposition");
        AppendMenuW(m,MF_STRING,ChooseNative,L"原生月牙   ·   Windows");
        CheckMenuRadioItem(m,ChooseLive,ChooseNative,
            preferred==Mode::Live?ChooseLive:ChooseNative,MF_BYCOMMAND);
        AppendMenuW(m,MF_STRING|(overlay.motion.enabled ? MF_CHECKED : 0),Motion,L"实时 · 原版按下与松开动画");
        AppendMenuW(m,MF_STRING|(overlay.motion.red ? MF_CHECKED : 0),Ignite,L"实时 · 点燃红月（下次松开熄灭）");
        AppendMenuW(m,MF_STRING|(overlay.motion.hover ? MF_CHECKED : 0),Hover,L"实时 · 停留时模拟悬停");
        AppendMenuW(m,MF_STRING|(overlay.effects.enabled ? MF_CHECKED : 0),Effects,L"实时 · 粒子与光晕");
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        if(trace.active()) AppendMenuW(m,MF_STRING,StopTrace,L"正在静默诊断 · 停止并保存");
        else AppendMenuW(m,actual==Mode::Paused ? MF_GRAYED|MF_STRING : MF_STRING,Inspect,
            L"开始静默诊断（60 秒）");
        if(!trace.active() && !trace.message().empty())
            AppendMenuW(m,MF_GRAYED|MF_STRING,0,trace.message().c_str());
        if(!trace.active() && !trace.directory().empty())
            AppendMenuW(m,MF_STRING,OpenLogs,L"打开诊断目录");
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        std::wstring pause=enabled ? L"暂停，恢复指针" : L"继续使用月牙";
        if(toggleRegistered) pause+=L"\tCtrl+Alt+M";
        AppendMenuW(m,MF_STRING,Toggle,pause.c_str());
        AppendMenuW(m,MF_STRING,Quit,quitRegistered ? L"退出并恢复\tCtrl+Alt+Shift+M" : L"退出并恢复");
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(wnd);
        const auto cmd=TrackPopupMenu(m,TPM_RIGHTBUTTON|TPM_RETURNCMD|TPM_NONOTIFY,
            pt.x,pt.y,0,wnd,nullptr);
        DestroyMenu(m);
        popup=false;
        if (closing) return;
        PostMessageW(wnd,WM_NULL,0,0);
        if(cmd==ChooseLive || cmd==ChooseNative) {
            preferred=cmd==ChooseLive?Mode::Live:Mode::Native;
            enabled=true;
            automatic=fullscreen();
            apply(true);
        } else if(cmd==Motion) {
            overlay.motion.enabled=!overlay.motion.enabled;
            overlay.motion.reset();
            follow();
        } else if(cmd==Ignite) {
            overlay.motion.red=!overlay.motion.red;
            overlay.motion.reset();
            follow();
        } else if(cmd==Hover) {
            overlay.motion.hover=!overlay.motion.hover;
            overlay.motion.reset();
            follow();
        } else if(cmd==Effects) {
            overlay.effects.enabled=!overlay.effects.enabled;
            follow(false,true);
        } else if(cmd==Inspect) {
            inspect();
        } else if(cmd==StopTrace) {
            trace.stop(L"manual");
        } else if(cmd==OpenLogs) {
            ShellExecuteW(wnd,L"open",trace.directory().c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        } else if(cmd==Toggle) toggle();
        else if(cmd==Quit) PostMessageW(wnd,WM_CLOSE,0,0);
    }
    void shutdown() {
        closing=true;
        if(popup) EndMenu();
        KillTimer(wnd,heartbeat);
        if(toggleRegistered) UnregisterHotKey(wnd,toggleKey);
        if(quitRegistered) UnregisterHotKey(wnd,exitKey);
        if(notifications) WTSUnRegisterSessionNotification(wnd);
        notifications=toggleRegistered=quitRegistered=false;
        guard.close();
        stopRendering();
        trace.stop(L"exit");
        removeTray();
    }
public:
    bool start(HWND w,Mode initial) {
        wnd=w;
        preferred=initial;
        taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
        Moon art;
        if(!art.load(96,102)) return false;
        ICONINFO info{};
        if (GetIconInfo(art.handle,&info)) {
            info.fIcon=TRUE;
            icon=CreateIconIndirect(&info);
            if(info.hbmMask) DeleteObject(info.hbmMask);
            if(info.hbmColor) DeleteObject(info.hbmColor);
        }
        if(!guard.start()) return false;
        toggleRegistered=RegisterHotKey(w,toggleKey,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,'M')!=FALSE;
        quitRegistered=RegisterHotKey(w,exitKey,MOD_CONTROL|MOD_ALT|MOD_SHIFT|MOD_NOREPEAT,'M')!=FALSE;
        notifications=WTSRegisterSessionNotification(w,NOTIFY_FOR_THIS_SESSION)!=FALSE;
        if(!SetTimer(w,heartbeat,400,nullptr) || !notify()) return false;
        automatic=fullscreen();
        apply();
        if(closing) return false;
        if(preferred==initial) notify(toggleRegistered && quitRegistered ?
            L"Ctrl+Alt+M 暂停或继续，Ctrl+Alt+Shift+M 退出。右键托盘月牙可切换模式。" :
            L"部分快捷键已被占用。请使用托盘月牙菜单，或再次启动本程序退出。");
        return true;
    }
    LRESULT dispatch(HWND w,UINT m,WPARAM a,LPARAM b) {
        if(!wnd) return DefWindowProcW(w,m,a,b);
        if(taskbarCreated && m==taskbarCreated && !closing) {
            tray=false;
            if(!notify()) failClosed();
            return 0;
        }
        switch(m) {
        case WM_INPUT:
            follow();
            clickFeedback(reinterpret_cast<HRAWINPUT>(b));
            return DefWindowProcW(w,m,a,b);
        case WM_TIMER:
            if(a==heartbeat) onHeartbeat();
            if(a==refresh) follow(true);
            if(a==animation) {
                if(overlay.animating()) follow(false,true);
                if(!overlay.animating()) { KillTimer(w,animation); ticking=false; }
            }
            if(a==diagnosis && !closing && !changing)
                trace.sample(actual,lastRoute,overlay,nativeCover);
            return 0;
        case WM_DISPLAYCHANGE:
            overlay.invalidateDisplay();
            return 0;
        case WM_WTSSESSION_CHANGE:
            if(a==WTS_SESSION_LOCK || a==WTS_SESSION_UNLOCK) {
                locked=a==WTS_SESSION_LOCK;
                apply();
            }
            return 0;
        case WM_POWERBROADCAST:
            if(a==PBT_APMSUSPEND || a==PBT_APMRESUMEAUTOMATIC || a==PBT_APMRESUMESUSPEND) {
                suspended=a==PBT_APMSUSPEND;
                apply();
            }
            return TRUE;
        case WM_HOTKEY:
            if(a==exitKey) PostMessageW(w,WM_CLOSE,0,0);
            else if(a==toggleKey && !popup) toggle();
            return 0;
        case trayMessage:
            if(b==WM_LBUTTONUP && !popup) toggle();
            else if(b==WM_RBUTTONUP) menu();
            return 0;
        case WM_QUERYENDSESSION:
            suspended=true;
            apply();
            return TRUE;
        case WM_ENDSESSION:
            if(a) shutdown();
            else { suspended=false; apply(); }
            return 0;
        case WM_CLOSE:
            shutdown();
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(w,m,a,b);
    }
};

LRESULT CALLBACK dispatch(HWND w,UINT m,WPARAM a,LPARAM b) {
    if (m==WM_NCCREATE) {
        auto cs=reinterpret_cast<CREATESTRUCTW*>(b);
        SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto app=reinterpret_cast<Desktop*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    return app ? app->dispatch(w,m,a,b) : DefWindowProcW(w,m,a,b);
}

int run(HINSTANCE instance,Mode initial) {
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpszClassName=ownerClass;
    wc.lpfnWndProc=dispatch;
    if(!RegisterClassW(&wc) || !Overlay::registerClass(instance)) return 1;
    Desktop app;
    // Hidden top-level window: receives shell broadcasts, no taskbar button.
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW,ownerClass,title,WS_POPUP,0,0,1,1,
        nullptr,nullptr,instance,&app);
    if(!window || !app.start(window,initial)) {
        if(window) SendMessageW(window,WM_CLOSE,0,0);
        MessageBoxW(nullptr,L"启动失败，已停止接管指针。请检查托盘、恢复进程和光标资源。",
            title,MB_OK|MB_ICONWARNING);
        return 2;
    }
    MSG msg{};
    int result=0;
    while((result=GetMessageW(&msg,nullptr,0,0))>0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (IsWindow(window)) SendMessageW(window,WM_CLOSE,0,0);
    return result<0 ? 1 : 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    int argc=0;
    LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv) return 1;
    const std::wstring arg=argc>1 ? argv[1] : L"";
    if(arg==L"--keeper") {
        const int result=keeper::watch(argc,argv);
        LocalFree(argv);
        return result;
    }
    LocalFree(argv);
    if(arg==L"--restore") {
        if(auto w=FindWindowW(ownerClass,nullptr)) PostMessageW(w,WM_CLOSE,0,0);
        return keeper::reloadScheme() ? 0 : 1;
    }
    if(!arg.empty() && arg!=L"--native") return 1;
    HANDLE singleton=CreateMutexW(nullptr,FALSE,mutexName);
    if(!singleton) return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        if(auto w=FindWindowW(ownerClass,nullptr)) PostMessageW(w,WM_CLOSE,0,0);
        CloseHandle(singleton);
        return 0;
    }
    const HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int result=1;
    if(SUCCEEDED(hr)) {
        result=run(instance,arg==L"--native" ? Mode::Native : Mode::Live);
        CoUninitialize();
    }
    CloseHandle(singleton);
    return result;
}
