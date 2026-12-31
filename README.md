# MONOCURSOR

Windows 桌面月牙指针。**MONOCURSOR** 在桌面运行，**CursorLab** 只在窗口内比较原生与实时渲染。两者独立，不需要游戏进程。

## 在本机使用

- 双击 `out\MONOCURSOR.exe`。右键托盘月牙切换模式。要排查遮挡，选[开始静默诊断（60 秒）](Docs/Desktop.md#静默诊断)，复现后选「停止并保存」。
- **Ctrl + Alt + M** 暂停 / 继续，**Ctrl + Alt + Shift + M** 退出并恢复。异常时见[恢复步骤](Docs/Desktop.md#恢复指针)。
- 只比较性能：先退出桌面版，再打开 `out\CursorLab.exe`。按 **1–4** 切模式，**空格**采集，**S** 导出，**Esc** 退出。

实时模式使用光标大小的透传窗口，遇到任务栏、开始菜单等可能遮住月牙的界面时临时用 Windows 原生月牙。文本、手形、调整大小和应用自定义指针不强制替换。默认黄月，按下左键切为青白强光，松开回黄。托盘可点燃红月、模拟悬停或关闭粒子与光晕。实时、原生及回退统一以斜星左上尖端点击。

## 从源码构建

Windows x64，Visual Studio 2022 的「使用 C++ 的桌面开发」组件和 Windows SDK。仓库只分发源码。先按[构建与素材约定](Docs/Development.md)准备四种 Tip 光标和星形素材（仅构建对比台时只需 Cyan-Tip）。

```powershell
.\build.cmd        # 桌面版和 Restore.cmd
.\build.cmd lab    # 仅对比工具
.\build.cmd all    # 两者都构建，输出到 out
```

源码按用途放在 `src/desktop`、`src/lab`、`src/common`。工具在 `tools/`，阶段进度写入文档；`local/` 与 `out/` 不进入版本库。

[文档清单](Docs/README.md) · [桌面操作](Docs/Desktop.md) · [对比实验](Docs/CursorLab.md) · [验收清单](Docs/Testing.md) · [变更记录](Docs/Changes.md)
