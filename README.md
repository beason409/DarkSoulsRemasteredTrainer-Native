# 黑暗之魂：重制版修改器 | Dark Souls Remastered Trainer

Steam《黑暗之魂：重制版》的离线单人修改器。适用于 Windows 10/11 x64，单个 EXE，双击即用。支持简体中文和英文，当前适配 Steam Build `10943698`。

> [!WARNING]
> 请不要在联机模式下使用本修改器。
>
> Do not use this trainer in online mode.

[下载正式版 / Download](https://github.com/beason409/DarkSoulsRemasteredTrainer-Native/releases/latest)

## 界面预览 / Screenshots

<table>
  <tr><th>简体中文</th><th>English</th></tr>
  <tr>
    <td><a href="docs/images/combat-zh-CN.png"><img src="docs/images/combat-zh-CN.png" width="400" alt="简体中文战斗与探索页面"></a></td>
    <td><a href="docs/images/combat-en.png"><img src="docs/images/combat-en.png" width="400" alt="Combat &amp; World page in English"></a></td>
  </tr>
</table>

<details>
<summary>其余三个页面 / More screens</summary>

<table>
  <tr><th>简体中文</th><th>English</th></tr>
  <tr><th colspan="2">资源与速度 / Resources &amp; Speed</th></tr>
  <tr>
    <td><a href="docs/images/resources-zh-CN.png"><img src="docs/images/resources-zh-CN.png" width="400" alt="简体中文资源与速度页面"></a></td>
    <td><a href="docs/images/resources-en.png"><img src="docs/images/resources-en.png" width="400" alt="Resources &amp; Speed page in English"></a></td>
  </tr>
  <tr><th colspan="2">属性编辑 / Attributes</th></tr>
  <tr>
    <td><a href="docs/images/attributes-zh-CN.png"><img src="docs/images/attributes-zh-CN.png" width="400" alt="简体中文属性编辑页面"></a></td>
    <td><a href="docs/images/attributes-en.png"><img src="docs/images/attributes-en.png" width="400" alt="Attributes page in English"></a></td>
  </tr>
  <tr><th colspan="2">添加物品 / Add Items</th></tr>
  <tr>
    <td><a href="docs/images/items-zh-CN.png"><img src="docs/images/items-zh-CN.png" width="400" alt="简体中文添加物品页面，正在搜索箭"></a></td>
    <td><a href="docs/images/items-en.png"><img src="docs/images/items-en.png" width="400" alt="Add Items page in English, searching for arrow"></a></td>
  </tr>
</table>

</details>

## 快速开始

1. 在游戏里选择「系统 → 网络设置 → 启动设置 → 离线启动」，重启游戏并载入角色。
2. 双击 `DarkSoulsRemasteredTrainer.exe`，等待自动连接。游戏和修改器的启动顺序不限。

点击功能旁的按键可设置全局快捷键，点击右上角的语言按钮可切换中英文。
语言和快捷键设置保存在本机，物品目录从本机游戏文件读取。

## 功能

| 页面 | 功能 |
| --- | --- |
| 战斗与探索 | 无限生命、无限精力、无限魔法使用次数、无限物品使用次数、编辑人性、100% 掉宝率、无敌、免疫地形影响、免疫异常状态、一击必杀、玩家伤害倍率 |
| 资源与速度 | 编辑魂、负重清零、无限装备耐久度、游戏速度（0.1–10 倍）、角色动作速度（0.5–20 倍） |
| 属性编辑 | 修改等级和体力、记忆力、持久力、力气、敏捷、耐力、智力、信仰 |
| 添加物品 | 按中英文名称或编号搜索，按类别筛选，选择数量后添加到背包 |
| 成就收集 | 读取当前角色随身背包，显示稀有武器和全部法术的已收集数量及缺项。可以按魔法、咒术、奇迹筛选。 |

成就收集页按本篇成就清单核对 47 件稀有武器、24 种魔法、19 种咒术和 23 种奇迹，武器强化和不同素材合成的同一武器会合并计数。[收集清单](https://www.goldphantom.com/tools/ds1/achievement-tracker/)

## English

Offline single-player trainer for Steam Dark Souls Remastered (Build `10943698`) on Windows x64. Start the game in offline mode, load your character, and open `DarkSoulsRemasteredTrainer.exe`. The trainer connects automatically. Use the language button in the top right to switch to English.

The Collections tab checks the current character's carried inventory against the base-game achievement lists. Choose Rare Weapons, All Spells, Sorceries, Pyromancies, or Miracles to see the progress and missing items.

## 开发工具与构建 / Development tools & build

本项目使用 **C++20、x64 汇编和 Win32**。在 Windows x64 上，需要 **64 位 PowerShell 7.4 或更新版本**以及 **Zig 0.15.2**。VS Code 配合 Microsoft C/C++ 扩展可按 F5 调试，Inkscape 用于导出图标，Git 用于版本管理。

[开发工具目录](dev-tools/) · [安装、调试和测试指南 / Developer guide](dev-tools/README.md)

在项目根目录打开 PowerShell 7，运行下面的命令。已配置 Zig 0.15.2 时可跳过安装。安装脚本校验官方压缩包的 SHA-256，并将编译器放入项目的 `artifacts/toolchain/`。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build-Native.ps1 -DebugBuild -RunChecks
```

调试版 EXE 和 PDB 位于 `artifacts/native/debug/win-x64/`。需要编译后打开窗口时用 `-DebugRun`。优化构建用 `./tools/Build-Native.ps1 -RunChecks`，EXE 和第三方许可文件位于 `artifacts/native/win-x64/`。

Run the commands above in 64-bit PowerShell 7.4 or newer on Windows x64. They install the pinned Zig compiler, check prerequisites, and build and test a debug executable. Open the repository in VS Code with the Microsoft C/C++ extension for F5 debugging. See the [developer guide](dev-tools/README.md) for offline installation, output paths, and diagnostic tools.
