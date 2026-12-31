#pragma once
#include <windows.h>
#include <cstring>
#include <string>

namespace shellprobe {
inline HWND root(HWND w) {
    if(!w) return nullptr;
    HWND r=GetAncestor(w,GA_ROOT);
    return r ? r : w;
}

struct Hit {
    HWND leaf=nullptr, window=nullptr;
    const wchar_t* via=L"none";
};
// The application is per-monitor DPI aware. Keep the actual hit separate
// from rectangular overlap; a transparent border is not a click target.
inline Hit at(POINT p,HWND surface) {
    for(int i=0;i<2;++i) {
        HWND leaf=i ? WindowFromPhysicalPoint(p) : WindowFromPoint(p);
        HWND w=root(leaf);
        if(w && w!=surface) return {leaf,w,i ? L"physical" : L"point"};
    }
    return {};
}
inline std::wstring basename(DWORD pid) {
    std::wstring name=L"?";
    HANDLE proc=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(proc) {
        wchar_t path[1024]{};
        DWORD n=1024;
        if(QueryFullProcessImageNameW(proc,0,path,&n)) {
            auto slash=wcsrchr(path,L'\\');
            name=slash ? slash+1 : path;
        }
        CloseHandle(proc);
    }
    return name;
}
inline const wchar_t* role(const std::wstring& exe,const wchar_t* cls) {
    if(!_wcsicmp(exe.c_str(),L"StartMenuExperienceHost.exe")) return L"start-host";
    if(wcsstr(cls,L"Toast") || wcsstr(cls,L"Notification")) return L"notification-class";
    if(!_wcsicmp(exe.c_str(),L"ShellExperienceHost.exe") ||
       !_wcsicmp(exe.c_str(),L"ShellHost.exe")) return L"shell-host";
    if(!_wcsicmp(exe.c_str(),L"explorer.exe") && wcsstr(cls,L"Xaml")) return L"shell-xaml";
    return L"other";
}
// Read-only optional diagnostic. Band IDs are not ordinal Z positions.
inline std::wstring band(HWND w) {
    using Query=BOOL(WINAPI*)(HWND,DWORD*);
    static Query query=[] {
        FARPROC proc=GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetWindowBand");
        Query fn=nullptr;
        static_assert(sizeof(fn)==sizeof(proc));
        std::memcpy(&fn,&proc,sizeof fn);
        return fn;
    }();
    DWORD value=0;
    return query && query(w,&value) ? std::to_wstring(value) : L"?";
}

class Detector {
    DWORD lastPid=0;
    std::wstring name;
public:
    bool host(HWND w) {
        DWORD pid=0;
        if(!w || !GetWindowThreadProcessId(w,&pid)) return false;
        if(pid!=lastPid) { name=basename(pid); lastPid=pid; }
        wchar_t cls[128]{};
        GetClassNameW(w,cls,128);
        const auto kind=role(name,cls);
        return wcscmp(kind,L"other")!=0 &&
            (wcscmp(kind,L"notification-class")!=0 || !_wcsicmp(name.c_str(),L"explorer.exe") ||
             !_wcsicmp(name.c_str(),L"ShellExperienceHost.exe") || !_wcsicmp(name.c_str(),L"ShellHost.exe"));
    }
};
}
