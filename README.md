# MONOCURSOR

一个 Windows 月牙光标实验。第一阶段用同一张贴图和同一个点击热点，对比 Windows 原生光标与 DirectComposition 实时跟随的开销和手感。

## 第一阶段：CursorLab

| 键 | 模式 |
| --- | --- |
| 1 | 当前 Windows 指针，作为基线 |
| 2 | Windows 原生月牙 |
| 3 | D3D11 + DirectComposition 实时月牙 |
| 4 | 上方原生、下方实时，横向移动观察两者是否错位 |

光标仅在测试窗口的网格内切换，不修改系统指针方案。按空格采集约 15 秒的进程 CPU、内存和移动消息统计，按 S 导出 CSV，按 Esc 退出。位置提交频率不等于显示帧率，也不代表端到端延迟。

## 从源码构建

需要 Windows x64、Visual Studio 2022 的「使用 C++ 的桌面开发」工具和 Windows SDK。

1. 自备有使用权的光标资源。仓库不分发游戏文件、贴图或生成的光标。
2. 将光标放在 `cursors/Moon-Cyan-Tip.cur`。当前读取器要求按 32、48、64 像素的顺序包含三档 32 位未压缩 BGRA 位图，带透明遮罩，不使用 PNG 压缩。
3. 在仓库根目录运行 `.\Phase1\build.cmd`，然后启动 `.\Phase1\CursorLab.exe`。光标会在编译时嵌入程序，运行时不依赖游戏。

也可用 `moon-source/make-cursors.ps1` 生成符合要求的光标：自备一张 128×32 的透明无损 WebP，按水平方向排四格，每格 32×32，第二格是测试用月牙。保存为 `moon-source/moon.webp`，在支持 WebP 解码的 Windows PowerShell 环境运行脚本。脚本使用固定文件名，已有同名光标时请先另存备份。

详细操作见 [第一阶段测试说明](Phase1/README.md)。
