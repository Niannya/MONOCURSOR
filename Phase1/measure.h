#pragma once
#include <psapi.h>
#include <commdlg.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
static double seconds(Time later, Time earlier) {
    return std::chrono::duration<double>(later-earlier).count();
}
static unsigned long long cpuTicks() {
    FILETIME created{}, exit{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &created, &exit, &kernel, &user);
    auto to64 = [](FILETIME t) {
        return (static_cast<unsigned long long>(t.dwHighDateTime)<<32) | t.dwLowDateTime;
    };
    return to64(kernel)+to64(user);
}
struct Result {
    int mode = 0;
    UINT dpi = 0;
    int side = 0;
    double duration = 0, cpu = 0, ws = 0, priv = 0, moves = 0, commits = 0;
    int cpus = 0;
};
struct Counters {
    unsigned long long ticks = 0;
    Time start{};
    unsigned moves = 0, commits = 0;
    void clear() {
        ticks = cpuTicks();
        start = Clock::now();
        moves = commits = 0;
    }
};
class Meter {
    Counters live, run;
    bool running = false;
    unsigned samples = 0;
    double totalWs = 0, totalPrivate = 0;
    const int cpus = static_cast<int>(std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
public:
    static constexpr int duration = 15;
    Result recent{};
    std::array<Result,4> latest{};
    std::vector<Result> history;
    int left = 0;
    bool active() const { return running; }
    void reset() {
        running = false;
        recent = {};
        live.clear();
    }
    void start() {
        left = duration;
        running = true;
        samples = 0;
        totalWs = totalPrivate = 0;
        run.clear();
    }
    void cancel() { running = false; }
    void move() { ++live.moves; if (running) ++run.moves; }
    void submit() { ++live.commits; if (running) ++run.commits; }

    // One low-frequency status timer for all modes. CPU time uses 100 ns ticks
    // normalized across logical CPUs. The counters are not display timestamps.
    bool tick(int mode, UINT dpi, int side) {
        const Time now = Clock::now();
        const auto ticks = cpuTicks();
        PROCESS_MEMORY_COUNTERS_EX mem{};
        GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof mem);
        auto calc = [&](const Counters& c) {
            const double t = std::max(0.001,seconds(now,c.start));
            return Result{mode,dpi,side,t,static_cast<double>(ticks-c.ticks)/(100000.0*t*cpus),
                mem.WorkingSetSize/1048576.0,mem.PrivateUsage/1048576.0,
                c.moves/t,c.commits/t,cpus};
        };
        recent = calc(live);
        live = {ticks, now, 0, 0};
        if (!running) return false;
        ++samples;
        totalWs += recent.ws;
        totalPrivate += recent.priv;
        const double elapsed = seconds(now,run.start);
        left = duration-static_cast<int>(elapsed);
        if (elapsed < duration) return false;
        Result result = calc(run);
        result.ws = totalWs/samples;
        result.priv = totalPrivate/samples;
        latest[mode] = result;
        history.push_back(result);
        running = false;
        return true;
    }
    void save(HWND window) const {
        if (history.empty()) return;
        wchar_t path[MAX_PATH]=L"Monocursor-results.csv";
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof dialog;
        dialog.hwndOwner = window;
        dialog.lpstrFilter = L"CSV (*.csv)\0*.csv\0\0";
        dialog.lpstrFile = path;
        dialog.nMaxFile = MAX_PATH;
        dialog.lpstrDefExt = L"csv";
        dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&dialog)) return;
        static const char* modes[]={"system","native","dcomp","paired"};
        std::string csv="round,mode,duration_s,dpi,moon_px,logical_cpus,process_cpu_pct,mean_working_set_MiB,mean_private_commit_MiB,mouse_moves_per_s,position_commits_per_s\r\n";
        unsigned id=0;
        for (const auto& x : history) {
            char row[320]{};
            sprintf_s(row,"%u,%s,%.3f,%u,%d,%d,%.5f,%.3f,%.3f,%.2f,%.2f\r\n",
                ++id,modes[x.mode],x.duration,x.dpi,x.side,x.cpus,
                x.cpu,x.ws,x.priv,x.moves,x.commits);
            csv += row;
        }
        FILE* file = nullptr;
        bool ok = _wfopen_s(&file,path,L"wb")==0;
        if (ok) {
            ok = std::fwrite(csv.data(),1,csv.size(),file)==csv.size();
            ok = std::fclose(file)==0 && ok;
        }
        if (!ok) MessageBoxW(window,L"写入 CSV 失败，请换一个可写位置。",L"MONOCURSOR",MB_ICONWARNING);
    }
};
