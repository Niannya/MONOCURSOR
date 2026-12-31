#pragma once
#include <array>
#include <string>
#include <vector>
#include "../common/moon.h"

// Only the keeper writes the session's normal-selection slot. There is no
// registry edit, and no change to the text, hand, busy or sizing slots.
enum class Mode { Paused, Live, Native };
namespace keeper {
enum Signal : unsigned { Owner, Quit, Restore, Live, Native, Pulse, Done, Failed, Count };
using Handles = std::array<HANDLE,Count>;
constexpr DWORD leaseMs = 6000;

inline bool reloadScheme() {
    return SystemParametersInfoW(SPI_SETCURSORS,0,nullptr,0)!=FALSE;
}

inline HCURSOR cloneCursor(HCURSOR original) {
    if (!original) return nullptr;
    return static_cast<HCURSOR>(CopyImage(original,IMAGE_CURSOR,0,0,0));
}

// Keep a real cursor handle for shape tracking, but leave all visible pixels
// to the live layer. For every pixel: (background AND 1) XOR 0 = background.
inline HCURSOR makeTransparentCursor() {
    const int width=GetSystemMetrics(SM_CXCURSOR);
    const int height=GetSystemMetrics(SM_CYCURSOR);
    if (width<=0 || height<=0) return nullptr;
    const size_t stride=((static_cast<size_t>(width)+15)/16)*2;
    const std::vector<BYTE> andMask(stride*height,0xff);
    const std::vector<BYTE> xorMask(stride*height,0x00);
    return CreateCursor(GetModuleHandleW(nullptr),0,0,width,height,
                        andMask.data(),xorMask.data());
}

struct Slot {
    HCURSOR backup=nullptr;
    bool restore() {
        if (!backup) return true;
        auto original=backup;
        backup=nullptr;
        if (SetSystemCursor(original,OCR_NORMAL)) return true;
        return reloadScheme();
    }
    bool install(Mode mode,const Moon& moon) {
        // A temporary native handoff is still part of the same lease. Never
        // snapshot our transparent cursor or flash the original between swaps.
        if (!backup) backup=cloneCursor(LoadCursorW(nullptr,IDC_ARROW));
        if (!backup) return false;
        // SetSystemCursor consumes its argument: never pass a shared handle.
        const auto replacement=mode==Mode::Live ? makeTransparentCursor() : cloneCursor(moon.handle);
        return replacement && SetSystemCursor(replacement,OCR_NORMAL);
    }
    ~Slot() { restore(); }
};

// Separate process, same executable. No file, desktop polling, or IPC server:
// only the parent's synchronization handle and private, inherited events.
inline int watch(int argc,LPWSTR* argv) {
    if (argc!=static_cast<int>(Count)+2) return 2;
    Handles h{};
    for (unsigned i=0;i<Count;++i) {
        wchar_t* end=nullptr;
        const auto number=wcstoull(argv[i+2],&end,10);
        if (!number || !end || *end) return 2;
        h[i]=reinterpret_cast<HANDLE>(number);
        DWORD flags=0;
        if(!GetHandleInformation(h[i],&flags)) return 2;
    }
    if (!GetProcessId(h[Owner]) || WaitForSingleObject(h[Owner],0)!=WAIT_TIMEOUT) return 2;
    Moon moon;
    Slot slot;
    auto loadNative=[&] {
        POINT p{};
        MONITORINFO mi{};
        mi.cbSize=sizeof mi;
        const int factor=GetCursorPos(&p) &&
            GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi)
            ? Moon::worldScale(mi.rcMonitor) : 1;
        return moon.load(96,102,factor,true);
    };
    if (!loadNative()) { SetEvent(h[Failed]); return 2; }
    if (!SetEvent(h[Done])) return 2;
    for (;;) {
        DWORD signaled=WaitForMultipleObjects(Done,h.data(),FALSE,slot.backup ? leaseMs : INFINITE);
        if (signaled==WAIT_OBJECT_0+Pulse) continue;
        if (signaled==WAIT_OBJECT_0+Owner || signaled==WAIT_OBJECT_0+Quit ||
            signaled==WAIT_TIMEOUT || signaled==WAIT_FAILED) break;
        bool ok=false;
        if (signaled==WAIT_OBJECT_0+Restore) ok=slot.restore();
        else if (signaled==WAIT_OBJECT_0+Live) ok=slot.install(Mode::Live,moon);
        else if (signaled==WAIT_OBJECT_0+Native) ok=loadNative() && slot.install(Mode::Native,moon);
        else break;
        if (!SetEvent(h[ok ? Done : Failed])) break;
    }
    return slot.restore() ? 0 : 1;
}

class Controller {
    Handles h{};
    HANDLE process=nullptr;
    bool changed=false;
    bool reply() const {
        HANDLE objects[]={process,h[Done],h[Failed]};
        return WaitForMultipleObjects(3,objects,FALSE,3000)==WAIT_OBJECT_0+1;
    }
public:
    Controller()=default;
    Controller(const Controller&)=delete;
    Controller& operator=(const Controller&)=delete;
    ~Controller(){ close(); }

    bool start() {
        if (!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),
                &h[Owner],SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,0)) return false;
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
        for (unsigned i=1;i<Count;++i) {
            h[i]=CreateEventW(&security,FALSE,FALSE,nullptr);
            if(!h[i]) return false;
        }
        wchar_t path[32768]{};
        DWORD len=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
        if (!len || len>=std::size(path)) return false;
        std::wstring args=L"\""+std::wstring(path)+L"\" --keeper";
        for (auto handle:h) args+=L" "+std::to_wstring(reinterpret_cast<UINT_PTR>(handle));
        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        if (!size) return false;
        std::vector<BYTE> attrs(size);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb=sizeof startup;
        startup.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&size)) return false;
        PROCESS_INFORMATION child{};
        BOOL launched=UpdateProcThreadAttribute(startup.lpAttributeList,0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST,h.data(),sizeof(HANDLE)*Count,nullptr,nullptr) &&
            CreateProcessW(path,args.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,
                nullptr,nullptr,&startup.StartupInfo,&child);
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        for (auto handle:h) SetHandleInformation(handle,HANDLE_FLAG_INHERIT,0);
        if (!launched) return false;
        CloseHandle(child.hThread);
        process=child.hProcess;
        return reply();
    }
    bool pulse() const {
        return process && WaitForSingleObject(process,0)==WAIT_TIMEOUT && SetEvent(h[Pulse]);
    }
    bool set(Mode mode) {
        if (!process) return false;
        if (mode==Mode::Paused && !changed) return true;
        Signal command=mode==Mode::Live ? Live : mode==Mode::Native ? Native : Restore;
        if (mode!=Mode::Paused) changed=true;
        if (!SetEvent(h[command]) || !reply()) return false;
        changed=mode!=Mode::Paused;
        return true;
    }
    void close() {
        if (process) {
            SetEvent(h[Quit]);
            DWORD result=1;
            const bool clean=WaitForSingleObject(process,2000)==WAIT_OBJECT_0 &&
                GetExitCodeProcess(process,&result) && result==0;
            if (!clean && changed) reloadScheme();
            CloseHandle(process);
            process=nullptr;
        }
        for (auto& handle:h) if (handle) { CloseHandle(handle); handle=nullptr; }
        changed=false;
    }
};
} // namespace keeper
