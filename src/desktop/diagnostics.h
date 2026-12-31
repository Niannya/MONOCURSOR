#pragma once
#include "guard.h"
#include "overlay.h"
#include <chrono>
#include <filesystem>
#include <map>

// Opt-in and local only. Observe the existing decision; never ask the renderer
// to update, change Z order or touch the cursor slot in order to take a sample.
class SilentTrace {
    using Clock=std::chrono::steady_clock;
    using Path=std::filesystem::path;
    using Text=std::wstring;
    HWND owner=nullptr;
    UINT_PTR timer=0;
    HANDLE file=INVALID_HANDLE_VALUE;
    Path folder;
    Text status, log, previous, before;
    Clock::time_point epoch{}, switchStart{};
    long long since=0;
    std::map<DWORD,Text> names;
    unsigned total=0,direct=0,estimated=0,knownInside=0;

    long long elapsed() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-epoch).count();
    }
    static Text id(const void* h) {
        wchar_t buf[24]{};
        swprintf_s(buf,L"0x%llX",static_cast<unsigned long long>(reinterpret_cast<UINT_PTR>(h)));
        return buf;
    }
    static Text quoted(Text s) {
        for (auto& ch:s) if(ch<32 || ch==L'"' || ch==L'\x2028' || ch==L'\x2029') ch=L'_';
        return L"\""+s+L"\"";
    }
    const Text& processName(DWORD pid) {
        auto [it,inserted]=names.try_emplace(pid,L"?");
        if(inserted && pid) it->second=shellprobe::basename(pid);
        return it->second;
    }
    Text window(HWND w,int z) {
        if(!w) return L"-";
        DWORD pid=0;
        if(!GetWindowThreadProcessId(w,&pid)) return id(w)+L":gone";
        wchar_t cls[256]{};
        GetClassNameW(w,cls,static_cast<int>(std::size(cls)));
        SetLastError(ERROR_SUCCESS);
        const LONG_PTR ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
        const auto top=(!ex && GetLastError()) ? L"?" : (ex&WS_EX_TOPMOST ? L"1" : L"0");
        DWORD cloak=0;
        const auto cloaked=SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloak,sizeof cloak))
            ? std::to_wstring(cloak) : L"?";
        return L"{hwnd="+id(w)+L" pid="+std::to_wstring(pid)+L" exe="+quoted(processName(pid))+
            L" hint="+shellprobe::role(processName(pid),cls)+L" band="+shellprobe::band(w)+L" cloak="+cloaked+
            L" class="+quoted(cls)+L" z="+(z<0 ? L"?" : std::to_wstring(z))+L" topmost="+top+
            L" visible="+(IsWindowVisible(w) ? L"1}" : L"0}");
    }
    // Probe only the cursor image on a private 32px bitmap. A shared handle
    // can remain equal when the slot switches between transparent and native.
    // Never read desktop pixels or keep the image.
    static const wchar_t* ink(HCURSOR cursor) {
        if(!cursor) return L"?";
        BITMAPINFO bi{};
        bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth=32;
        bi.bmiHeader.biHeight=-32;
        bi.bmiHeader.biPlanes=1;
        bi.bmiHeader.biBitCount=32;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc) return L"?";
        void* data=nullptr;
        HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&data,nullptr,0);
        auto old=bmp ? SelectObject(dc,bmp) : nullptr;
        const wchar_t* result=L"?";
        if(old && old!=HGDI_ERROR && data) {
            auto pixels=static_cast<DWORD*>(data);
            constexpr DWORD bg=0x00346586;
            for(int i=0;i<1024;++i) pixels[i]=bg;
            if(DrawIconEx(dc,0,0,cursor,32,32,0,nullptr,DI_NORMAL) && GdiFlush()) {
                result=L"blank";
                for(int i=0;i<1024;++i) {
                    if((pixels[i]&0xffffff)!=bg) { result=L"ink"; break; }
                }
            }
            SelectObject(dc,old);
        }
        DeleteDC(dc);
        if(bmp) DeleteObject(bmp);
        return result;
    }
    static Text cursorInfo(CURSORINFO& ci,bool probe,bool* success=nullptr) {
        ci.cbSize=sizeof ci;
        const bool ok=GetCursorInfo(&ci)!=FALSE;
        if(success) *success=ok;
        if(!ok) return L"cursor=unavailable";
        Text s=L"cursor="+id(ci.hCursor)+L" flags="+std::to_wstring(ci.flags)+
            L" showing="+((ci.flags&CURSOR_SHOWING) ? L"1" : L"0")+
            L" suppressed="+((ci.flags&CURSOR_SUPPRESSED) ? L"1" : L"0")+
            L" arrow="+(ci.hCursor && ci.hCursor==LoadCursorW(nullptr,IDC_ARROW) ? L"1" : L"0");
        if(probe) { s+=L" glyph="; s+=ink(ci.hCursor); }
        return s;
    }
    static const wchar_t* decision(Overlay::Route route,const Overlay& overlay) {
        switch(route) {
        case Overlay::Route::Live: return L"live";
        case Overlay::Route::Native:
            if(overlay.coverKind()==Occlusion::Hit::Taskbar) return L"taskbar";
            if(overlay.coverKind()==Occlusion::Hit::Window) return L"window";
            if(overlay.coverKind()==Occlusion::Hit::Shell) return L"shell-hit";
            return L"settling";
        case Overlay::Route::Other: return L"other-cursor";
        case Overlay::Route::Hidden: return L"hidden";
        case Overlay::Route::Failed: return L"failed";
        default: return L"unavailable";
        }
    }
    void flushSpan(long long now) {
        if(previous.empty()) return;
        log+=L"t_ms="+std::to_wstring(since)+L" span_ms="+std::to_wstring(now-since)+L" "+previous+L"\r\n";
        previous.clear();
    }
    bool openLog() {
        std::vector<wchar_t> exe(32768);
        DWORD n=GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
        if(!n || n>=exe.size()) return false;
        Path dir=Path(exe.data()).parent_path();
        std::error_code ec;
        const Path local=dir.parent_path()/L"local";
        folder=dir.filename()==L"out" && std::filesystem::is_directory(local,ec)
            ? local/L"Results" : dir/L"diagnostics";
        std::filesystem::create_directories(folder,ec);
        if(ec) return false;
        SYSTEMTIME t{};
        GetSystemTime(&t);
        wchar_t name[96]{};
        swprintf_s(name,L"MONOCURSOR-%04u%02u%02u-%02u%02u%02u-%03uZ-%lu.log",
            t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId());
        file=CreateFileW((folder/name).c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL,nullptr);
        if(!active()) return false;
        status=name;
        log=L"MONOCURSOR trace v2 | UTC "+status+L" | ms since start | z=0 front, ? unknown\r\n";
        return true;
    }
public:
    bool active() const { return file!=INVALID_HANDLE_VALUE; }
    const Text& message() const { return status; }
    const Path& directory() const { return folder; }
    void start(HWND w,UINT_PTR key) {
        if(active()) return;
        owner=w;
        timer=key;
        if(!SetTimer(w,key,50,nullptr)) { status=L"诊断计时器启动失败"; return; }
        if(!openLog()) {
            KillTimer(w,key);
            status=L"诊断日志创建失败，请检查目录写入权限";
            folder.clear();
            return;
        }
        epoch=Clock::now();
        total=direct=estimated=knownInside=0;
    }
    void stop(const wchar_t* reason) {
        if(!active()) return;
        KillTimer(owner,timer);
        const auto now=elapsed();
        flushSpan(now);
        log+=L"samples="+std::to_wstring(total)+L" directHits="+std::to_wstring(direct)+
            L" estimatedHits="+std::to_wstring(estimated)+L" missingHits="+std::to_wstring(total-direct-estimated)+
            L" knownInside="+std::to_wstring(knownInside)+L"\r\n";
        log+=L"t_ms="+std::to_wstring(now)+L" stop="+reason;
        if(!wcscmp(reason,L"fullscreen")) log+=L" foreground="+window(GetForegroundWindow(),-1);
        log+=L"\r\n";
        const int len=static_cast<int>(log.size());
        const int bytes=WideCharToMultiByte(CP_UTF8,0,log.data(),len,nullptr,0,nullptr,nullptr);
        std::string out="\xef\xbb\xbf";
        out.resize(3+bytes);
        DWORD written=0;
        const bool ok=bytes>0 && WideCharToMultiByte(CP_UTF8,0,log.data(),len,out.data()+3,
            bytes,nullptr,nullptr)==bytes && WriteFile(file,out.data(),static_cast<DWORD>(out.size()),
            &written,nullptr) && written==out.size();
        const bool closed=CloseHandle(file)!=FALSE;
        file=INVALID_HANDLE_VALUE;
        status=(ok && closed ? L"已保存：" : L"写入失败：")+status;
        log.clear();
        names.clear();
    }
    void sample(Mode mode,Overlay::Route route,const Overlay& overlay,bool nativeCover) {
        if(!active()) return;
        const auto now=elapsed();
        if(now>=60000) { stop(L"timeout"); return; }
        if(log.size()>=1024*1024) { stop(L"size-limit"); return; }
        if(mode==Mode::Paused) { stop(L"pause"); return; }
        CURSORINFO ci{};
        Text s=mode==Mode::Native ? L"mode=native route=native" : Text(L"mode=live route=")+decision(route,overlay);
        s+=nativeCover ? L" nativeCover=1 " : L" nativeCover=0 ";
        bool read=false;
        s+=cursorInfo(ci,true,&read);
        POINT p{};
        const bool pos=GetCursorPos(&p)!=FALSE;
        if(!pos && read) p=ci.ptScreenPos;
        const bool located=pos || read;
        s+=pos ? L" pos=cursor-pos" : read ? L" pos=cursor-info" : L" pos=unavailable";
        const HWND surface=overlay.surfaceWindow();
        const HWND match=mode==Mode::Live && route==Overlay::Route::Native ? overlay.matchedWindow() : nullptr;
        auto target=located ? shellprobe::at(p,surface) : shellprobe::Hit{};
        const HWND fg=GetForegroundWindow();
        // An independent, bounded Z snapshot. The hit-test root, the cached
        // intersecting window and the actual foreground window can differ.
        int zs=-1,zm=-1,zh=-1,zf=-1,zg=-1,zc=-1;
        HWND geo=nullptr,candidate=nullptr;
        HWND w=GetTopWindow(nullptr);
        for(int z=0;w && z<256;++z,w=GetWindow(w,GW_HWNDNEXT)) {
            if(w==surface) zs=z;
            if(w==match) zm=z;
            if(w==target.window) zh=z;
            if(w==fg) zf=z;
            if(!located || w==surface || candidate || !IsWindowVisible(w) || IsIconic(w)) continue;
            RECT bounds{};
            if(!GetWindowRect(w,&bounds) || !PtInRect(&bounds,p)) continue;
            DWORD cloaked=0;
            if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof cloaked)) && cloaked) continue;
            if(!geo) { geo=w; zg=z; }
            DWORD pid=0;
            wchar_t cls[128]{};
            GetClassNameW(w,cls,128);
            if(GetWindowThreadProcessId(w,&pid) && wcscmp(shellprobe::role(processName(pid),cls),L"other")) {
                candidate=w;
                zc=z;
            }
        }
        // Search shell classes independently if Z traversal missed a flyout.
        // Evidence only: do not mistake the rectangle for an input target.
        if(located && !candidate) {
            for(auto cls:{L"Windows.UI.Core.CoreWindow",L"XamlExplorerHostIslandWindow"}) {
                HWND peer=nullptr;
                for(int i=0;i<32;++i) {
                    peer=FindWindowExW(nullptr,peer,cls,nullptr);
                    if(!peer) break;
                    RECT bounds{};
                    if(!IsWindowVisible(peer) || IsIconic(peer) || !GetWindowRect(peer,&bounds) ||
                       !PtInRect(&bounds,p)) continue;
                    DWORD cloak=0,pid=0;
                    if(SUCCEEDED(DwmGetWindowAttribute(peer,DWMWA_CLOAKED,&cloak,sizeof cloak)) && cloak) continue;
                    if(GetWindowThreadProcessId(peer,&pid) &&
                       wcscmp(shellprobe::role(processName(pid),cls),L"other")) { candidate=peer; break; }
                }
                if(candidate) break;
            }
        }
        ++total;
        if(target.window) ++direct;
        else if(geo) { target.window=geo; target.via=L"rect-estimate"; zh=zg; ++estimated; }
        const HWND hit=target.window;
        const HWND basis=match ? match : hit;
        RECT r{};
        const auto inside=!located ? L"no-position" : !basis ? L"no-window" :
            !GetWindowRect(basis,&r) ? L"no-rect" : PtInRect(&r,p) ? L"1" : L"0";
        if(*inside==L'1' || *inside==L'0') ++knownInside;
        s+=L" surface="+window(surface,zs)+L" match="+window(match,zm)+L" inside="+inside+
            L" insideOf="+(match ? L"match" : hit ? L"hit" : L"none")+
            L" hit="+window(hit,zh)+L" hitVia="+target.via+L" foreground="+window(fg,zf)+
            L" geometry="+window(geo,zg)+L" shellCandidate="+window(candidate,zc);
        if(target.leaf && target.leaf!=hit) s+=L" leaf="+window(target.leaf,-1);
        if(s==previous) return;
        flushSpan(now);
        since=now;
        previous=std::move(s);
    }
    // Only lightweight reads before the keeper call; do the detailed work
    // after the visible handoff, not between swapping slots and hiding.
    void beginSwap() {
        CURSORINFO ci{};
        before=cursorInfo(ci,false);
        switchStart=Clock::now();
    }
    void endSwap(bool toNative,bool ok,Overlay::Route route,const Overlay& overlay) {
        const auto us=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-switchStart).count();
        const auto now=elapsed();
        CURSORINFO ci{};
        const Text after=cursorInfo(ci,false);
        flushSpan(now);
        log+=L"t_ms="+std::to_wstring(now)+L" swap="+(toNative ? L"live->native" : L"native->live")+
            L" reason="+decision(route,overlay)+L" ok="+(ok ? L"1" : L"0")+
            L" handoff_us="+std::to_wstring(us)+L" before=("+before+L") after=("+after+L")\r\n";
        if(ok) sample(Mode::Live,route,overlay,toNative);
        else stop(L"handoff-failed");
    }
};
