# 开发与交付

## 目录约定

```text
build.cmd                   唯一构建入口
src/
  desktop/                  托盘、跟随窗口、遮挡判断、恢复进程、桌面资源
  lab/                      窗口对比程序、采样与 CSV 导出、测试台资源
  common/                   CUR 读取、D3D11 与 DirectComposition 共享代码
tools/                      离线素材生成脚本
Docs/                       使用、设计、开发、验收和版本记录
local/                      本地输入与记录，Git 忽略
  cursors/                  多尺寸 .cur
  moon-source/              自备原图
  Results/                  手动导出的测量数据
  obj/                      本地迁移快照和改动记录
out/                        可执行文件和 Restore.cmd，Git 忽略
  obj/                      两个构建目标各自的 .obj 和 .res
```

本机原有的两个预览页在 `local/preview.html` 与 `local/moon-states.html`，相对引用保持不变。游戏目录独立，不是构建输入，不移动或打包。新功能加在现有组件内；只有需要独立运行的工具才新增构建目标。阶段名仅用于[路线](Roadmap.md)和[变更记录](Changes.md)。

## 第一次构建

使用 Windows x64、Visual Studio 2022 或 Build Tools 的 x64 C++ 工具链及 Windows SDK。脚本用 vswhere 查找 MSVC，调用 VsDevCmd、rc 和 cl，采用 C++17、UTF-8、/O2、/MT、/W4。无需在管理员终端运行。

1. 准备自有资源 `local/cursors/Moon-Cyan-Tip.cur`。文件名固定；不能用重命名的 PNG。两套资源脚本均按项目根目录解析路径，以 RCDATA 101 嵌入 CUR，并嵌入各自的 DPI 清单。
2. 退出要重新构建的程序，确认桌面版的恢复进程也已正常退出。
3. 在项目根目录用 PowerShell 运行：

| 命令 | 更新的目标 |
| --- | --- |
| `.\build.cmd` 或 `.\build.cmd desktop` | `out/MONOCURSOR.exe`、`out/Restore.cmd` |
| `.\build.cmd lab` | `out/CursorLab.exe` |
| `.\build.cmd all` | 以上全部 |

构建不会启动程序。核对输出的 Built 路径和 `$LASTEXITCODE`（成功为 0）。失败时不要把之前遗留的 EXE 当成本次结果。若提示缺失素材，检查目录与文件名；找不到 rc 或 cl 时检查 SDK 和 C++ 组件；链接无法写入目标时先正常退出旧程序。

## 素材约定

- [读取器](../src/common/moon.h)期望可信的 CUR：按 32、48、64 像素顺序恰好三档，每档是 40 字节 BITMAPINFOHEADER、未压缩 32 位 BGRA、底行优先的颜色平面及按 4 字节对齐的 1 位 AND 遮罩。热点写在目录项内。
- 可选生成：自备 128×32 无损透明 WebP，四格横排，各 32×32，保存为 `local/moon-source/moon.webp`。在有 WebP 解码器的 Windows PowerShell 中执行 `.\tools\make-cursors.ps1`。文件已齐时跳过此步。
- 脚本生成 Gold / Cyan / Ruby / Pink，各含 Tip（12,6）与 Notch（11,12）两套热点，按尺寸同比缩放。使用 CreateNew，已有文件会中止，可能只生成一部分。先另存全部同名文件再生成。对比台只编入 Cyan-Tip。桌面目标还需 Gold、Ruby、Pink 的 Tip 文件，以及 local/moon-source/star-particle.bgra（64×64，直通 BGRA，顶行在前，无文件头）。将自备星图用 WPF BitmapDecoder 解码为 Bgra32，再以 256 字节行距 CopyPixels 即可。贴图和二进制仅本地使用。
- 两个程序运行时都不读取素材目录。更换资源后需重新构建；共享头或资源格式有改动时要同时构建两者。

## 提交与交付检查

1. 运行 `git status --short --untracked-files=all`、`git diff --check`，核对未跟踪的新文件和旧路径删除是否成对。只暂存本次相关的源码、文档、脚本及旧路径，不强制添加被忽略的文件。
2. 更新[变更记录](Changes.md)，写清已编译与已实测的区别。按[验收表](Testing.md)记录环境和结果；不要把待验写成通过。
3. 本机拷贝桌面版时保持 EXE 与 Restore.cmd 同目录。对比台只需自己的 EXE。不要打包 obj、快照、原始测试记录或游戏目录。EXE 已含图像，公开分发二进制前也要确认素材许可；源码与个人素材分开管理。

桌面资源 106：local/moon-source/moon-fx.alpha，依次拼接 feathered-circle2、moon-normal-particles、flame-particle 的 128×128、3×3、21×23 单字节透明度平面（行优先，共 16876 字节）。同星粒资源一样仅本地保存。

资源 107：local/moon-source/point-light.r8，原始 neutral_point_light.webp 解码后的红通道，256×256，行优先。仅保存在本机，打包进桌面程序。
