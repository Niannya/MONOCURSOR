# 桌面架构与设计决策

## 两条显示路径

[桌面控制器](../src/desktop/desktop.cpp)管理隐藏消息窗口、托盘、热键、会话及电源事件。[恢复进程](../src/desktop/guard.h)是同一 EXE 的内部启动方式，只有它负责平时修改普通选择槽。紧急恢复命令是例外。

| 状态 | Windows 普通选择槽 | 实时图层 | 离开条件 |
| --- | --- | --- | --- |
| 暂停 | 接管前的指针 | 已释放 | 手动继续，或自动暂停条件消失 |
| 原生 | 完整月牙 | 已释放 | 用户切模式或暂停 |
| 实时 · 正常 | 全透明 | 在热点位置显示 | 遇到遮挡、指针换形、暂停或设备故障 |
| 实时 · 临时原生 | 完整月牙 | 隐藏，保留设备和输入 | 普通箭头离开可能的遮挡区，边界稳定后返回 |

`preferred` 是首选模式，`actual` 是应用暂停条件后的模式；`nativeCover` 只在实时运行期间表示临时接管。非普通箭头或系统隐藏指针时隐藏图层，不改应用选用的形状，等普通箭头出现再判断。图层初始化、定位或设备检查失败则切到完整原生模式，需用户重新选择实时。

## 跟随和遮挡

1. 实时模式用 WM_INPUT 唤醒，不累计相对位移；通过 [GetCursorInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcursorinfo) 取位置、可见状态和句柄。40 ms 维护定时器负责静止时的换形、设备与窗口变化，并非把运动限制到 25 帧。
2. [Overlay](../src/desktop/overlay.h)使用不激活、鼠标穿透的光标大小窗口。内容固定在原点，窗口左上角 = 屏幕指针 − 当前档热点 − 旋转留白。四张贴图在设备初始化或换档时预上传，切色复用已有表面，旋转和缩放以热点为中心。遮挡判断仍以未旋转的画布为准。移动时保持 SWP_NOZORDER；只在创建时设置 WS_EX_TOPMOST，不周期性提到最前，不把窗口铺满屏幕。
3. **为什么部分窗口会盖住月牙？** [Windows 窗口层级](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#z-order)允许多个置顶窗口同时存在。透明箭头本身没有可见像素，实时小窗口一旦被盖住，光标就可能看不见。另一种情况是应用选择了自己的光标，程序按设计隐藏图层。只凭应用名称无法区分两者。
4. [Occlusion](../src/desktop/occlusion.h)按约 40 ms 的最短间隔更新候选矩形。包含主、副任务栏和沿 [GW_HWNDPREV](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindow) 找到的上层窗口。遍历有上限（16 个副任务栏、128 个上层窗口）。排除隐藏、最小化、空矩形、已知整体透明和 DWM 隐藏的候选。鼠标移动时比较整个月牙外框，不等到斜星左上尖端也被盖住才切换。
5. 命中时先让恢复进程装入原生月牙，再隐藏图层。离开时有 4 像素余量，从最近一次命中起等待至少 120 ms 才恢复；先定位显示小窗口，再切回透明箭头。等待只控制路径转换，不延迟原生指针移动。只在路径变化时请求切换，避免每条移动消息都写系统指针。

这是几何估计，不读取屏幕内容。不规则透明区域可能多触发原生显示，快速弹窗可能先于缓存刷新，特殊合成层也可能不在候选中。跨进程交接耗时和边缘闪动仍需手测。

## 静默诊断的观测边界

实时路径在原有约 40 ms 的候选刷新时额外查询热点命中的系统宿主。不要求通知取得焦点。原候选未命中时才使用该宿主回退，仍沿用原来的恢复等待。不开诊断也有效。不会写入窗口分带或反复置顶。

诊断 v2 使用 [GetCursorPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcursorpos) 独立定位，失败时使用成功的 GetCursorInfo 结果，结构体大小不再用于判断成功。常规命中失败时尝试 [WindowFromPhysicalPoint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfromphysicalpoint)，最后才标注明确的矩形估计。诊断额外查找 CoreWindow 和 XAML 窗口，记录前台、命中子窗口及相关候选的进程名和类，不采集通知内容。GetWindowBand 是可选的非公开只读查询，缺失时记 ?，结果不参与回退。

- [SilentTrace](../src/desktop/diagnostics.h) 默认不工作。托盘命令启动独立的 50 ms 诊断定时器，复用既有消息循环，不改变 40 ms 维护周期，不调用跟随或重新置顶。仅在交接时额外记录切换前后与耗时。采样会增加少量工作，测常态性能时关闭。
- `match` 来自原遮挡判断的首个命中项，不重新选取；`hit` 是 [WindowFromPoint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfrompoint) 返回窗口的顶层祖先，跳过隐藏或禁用窗口。以 [GetTopWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-gettopwindow) 为起点，按当前顺序最多查看 256 个顶层窗口，仅保存相关窗口的信息。快照发生在决策后，窗口可能已改变、消失或超出遍历范围。
- 系统槽的图像可能改变而句柄不变。额外用 [DrawIconEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawiconex) 将当前光标画到 32×32 内存位图，只记录 RGB 是否改变。此探针不检测被其他窗口覆盖的最终像素。
- 相同状态合并为时间段；60 秒或缓冲约 100 万个宽字符时停止，暂停与正常退出也收尾。不会自动续录或上传。完整字段见[桌面手册](Desktop.md#静默诊断)。

## 恢复与失败处理

- [SetSystemCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setsystemcursor) 接收副本，不传入共享句柄。第一次接管备份原始箭头；临时来回切换沿用同一份备份，暂停或退出时归还。手动切换模式会先恢复再建立新的接管期。
- 控制器以继承的事件和进程句柄与恢复进程通信，约 400 ms 发送一次心跳。恢复进程在主进程退出、接到退出事件或接管期间约 6 秒未收到信号时尝试还原。控制请求等待应答上限 3 秒；异常时停止显示并尝试清理，必要时重载已保存方案。
- 两个进程同时被结束时没有后台服务兜底。使用[独立恢复入口](Desktop.md#恢复指针)。不修改注册表里的永久方案，不记录轨迹，不向其他程序注入代码。

## 对比台为什么单独保留

[CursorLab](../src/lab/main.cpp)只在自己的测试区设置指针，用同一份 [Moon / MoonLayer](../src/common/moon.h) 对比 Windows 光标和 DirectComposition 视觉层偏移。桌面版移动窗口，还多出遮挡判断、托盘和恢复进程。两者共享像素与热点，不共享性能结论。
