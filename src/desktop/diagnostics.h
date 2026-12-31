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
        if(inserted && pid) {
            HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            if(p) {
                wchar_t path[1024]{};
                DWORD n=static_cast<DWORD>(std::size(path));
                if(QueryFullProcessImageNameW(p,0,path,&n)) {
                    const auto slash=wcsrchr(path,L'\\');
                    it->second=slash ? slash+1 : path;
                }
                CloseHandle(p);
            }
        }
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
        return L"{hwnd="+id(w)+L" pid="+std::to_wstring(pid)+L" exe="+quoted(processName(pid))+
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
    static Text cursorInfo(CURSORINFO& ci,bool probe) {
        ci.cbSize=sizeof ci;
        if(!GetCursorInfo(&ci)) { ci={}; return L"cursor=unavailable"; }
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
        log=L"MONOCURSOR trace v1 | UTC "+status+L" | ms since start | z=0 front, ? unknown\r\n";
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
    }
    void stop(const wchar_t* reason) {
        if(!active()) return;
        KillTimer(owner,timer);
        const auto now=elapsed();
        flushSpan(now);
        log+=L"t_ms="+std::to_wstring(now)+L" stop="+reason+L"\r\n";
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
        s+=cursorInfo(ci,true);
        const HWND surface=overlay.surfaceWindow();
        const HWND match=mode==Mode::Live && route==Overlay::Route::Native ? overlay.matchedWindow() : nullptr;
        const HWND point=ci.cbSize ? WindowFromPoint(ci.ptScreenPos) : nullptr;
        const HWND hit=point ? GetAncestor(point,GA_ROOT) : nullptr;
        // An independent, bounded Z snapshot. The hit-test root, the cached
        // intersecting window and the actual foreground window can differ.
        int zs=-1,zm=-1,zh=-1;
        HWND w=(surface || match || hit) ? GetTopWindow(nullptr) : nullptr;
        for(int z=0;w && z<256;++z,w=GetWindow(w,GW_HWNDNEXT)) {
            if(w==surface) zs=z;
            if(w==match) zm=z;
            if(w==hit) zh=z;
            if((!surface || zs>=0) && (!match || zm>=0) && (!hit || zh>=0)) break;
        }
        RECT r{};
        const auto inside=ci.cbSize && match && GetWindowRect(match,&r)
            ? (PtInRect(&r,ci.ptScreenPos) ? L"1" : L"0") : L"?";
        s+=L" surface="+window(surface,zs)+L" match="+window(match,zm)+L" inside="+inside+
            L" hit="+window(hit,zh);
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
