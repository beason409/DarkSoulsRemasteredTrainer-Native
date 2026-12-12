# 开发工具 / Development tools

本项目用 **C++20、x64 汇编和 Win32** 开发，使用 C 版 [puff 解压器](../src/DarkSoulsRemasteredTrainer.Native/vendor/README.md)读取游戏资源。在 Windows 10/11 x64 上构建需要 **64 位 PowerShell 7.4 或更新版本**和 **Zig 0.15.2**。玩家可以直接[下载正式版](https://github.com/beason409/DarkSoulsRemasteredTrainer-Native/releases/latest)。

## 安装与环境检查

在项目根目录打开 PowerShell 7。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build-Native.ps1 -DebugBuild -RunChecks
```

[安装脚本](Install-Zig.ps1)下载官方 Windows x64 ZIP，按 [Zig.psd1](Zig.psd1) 锁定的 SHA-256 校验，再解压到 `artifacts/toolchain/`。重复运行会复用已安装的版本。构建和测试可以离线执行，物品目录在修改器运行时从本机游戏文件读取。版本与校验值可在 [Zig 官方版本索引](https://ziglang.org/download/index.json) 的 `0.15.2 → x86_64-windows` 中核对。

离线准备时，把[官方 ZIP](https://ziglang.org/download/0.15.2/zig-x86_64-windows-0.15.2.zip)放到项目的上一级目录，再运行下面的命令。

```powershell
./dev-tools/Install-Zig.ps1 -ArchivePath ../zig-x86_64-windows-0.15.2.zip
```

已安装 Zig 0.15.2 时，可直接进行环境检查。[编译器查找脚本](Resolve-Zig.ps1)依次使用 `-ZigPath`、环境变量 `DSR_ZIG_PATH`、项目内的 Zig 和系统 PATH。使用外部工具链时，可给环境检查和构建命令传入同一个 `-ZigPath`，指向 `zig.exe`。

## 工具与用途

| 工具 | 用途 | 何时需要 |
| --- | --- | --- |
| [Zig 0.15.2](https://ziglang.org/download/) | `zig c++` 编译 C++20，`zig cc` 编译 C11 和 x64 汇编，`zig rc` 编译图标、清单和版本资源 | 构建必需 |
| [PowerShell 7.4+](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-windows) | 安装工具链、构建 EXE、检查 PE 文件和运行回归测试 | 构建必需，使用 64 位版本 |
| [VS Code](https://code.visualstudio.com/download) 和 [Microsoft C/C++ 扩展](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools) | 使用 PDB 进行源码断点调试 | F5 调试 |
| [Inkscape](https://inkscape.org/release/) | 编辑 SVG 并渲染多尺寸图标 | 更新图标 |
| [Git for Windows](https://git-scm.com/install/windows) | 版本管理和 GitHub 同步 | 参与开发 |

## 构建、测试与调试

| 目标 | 在项目根目录执行 | 输出目录 |
| --- | --- | --- |
| 编译调试版并运行回归测试 | `./tools/Build-Native.ps1 -DebugBuild -RunChecks` | `artifacts/native/debug/win-x64/` |
| 编译调试版、测试并打开修改器 | `./tools/Build-Native.ps1 -DebugRun -RunChecks` | `artifacts/native/debug/win-x64/` |
| 编译优化版并运行回归测试 | `./tools/Build-Native.ps1 -RunChecks` | `artifacts/native/win-x64/` |
| 编译只读会话记录器并运行自检 | `./tools/Build-Native.ps1 -SessionWatchOnly -RunChecks` | `artifacts/native/session-watch/` |

[构建脚本](../tools/Build-Native.ps1)会检查 EXE 的 Windows x64 格式和导入库，并为修改器生成 `THIRD-PARTY-NOTICES.txt`。[回归测试](../tools/DsrNativeChecks/)覆盖功能逻辑、物品与收集检查及快捷键，可以在游戏关闭时执行。只读会话记录器用于核对会话切换和角色状态。编译后可运行 `./artifacts/native/session-watch/DsrSessionWatch.exe --help` 查看记录选项。

在 VS Code 中打开仓库根目录，安装 Microsoft C/C++ 扩展，按 **F5**。[编译任务](../.vscode/tasks.json)生成调试 EXE 和 PDB。[启动配置](../.vscode/launch.json)接着打开调试器。已有调试窗口运行时，先关闭窗口再编译。

## 图标导出

[图标导出脚本](Export-Icon.ps1)用 Inkscape 将 [App.svg](../src/DarkSoulsRemasteredTrainer.Native/Assets/App.svg)渲染为七种尺寸的 PNG，再合成 `artifacts/icon/App.ico`。如果 Inkscape 不在 PATH，可通过 `-InkscapePath` 指定 `inkscape.com`。

```powershell
./dev-tools/Export-Icon.ps1
```

构建时使用仓库里现有的 [App.ico](../src/DarkSoulsRemasteredTrainer.Native/Assets/App.ico)。项目内的编译器、缓存、图标预览和验证产物均在 Git 忽略的 `artifacts/` 目录。

## English quick start

Use 64-bit PowerShell 7.4 or newer on Windows x64. The three commands at the top install Zig 0.15.2 under `artifacts/toolchain/`, check the environment, and build and test the debug EXE. For offline installation, pass the official ZIP to `Install-Zig.ps1 -ArchivePath`. For VS Code debugging, install Microsoft C/C++ and press F5. Use `-DebugRun -RunChecks` to build, test, and open the trainer from PowerShell. The optimized build and license notices are under `artifacts/native/win-x64/`.
