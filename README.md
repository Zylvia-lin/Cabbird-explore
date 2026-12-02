# WorldExplorer（探索导航）

![Status](https://img.shields.io/badge/Status-Archived-red.svg)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![Cabbird ABI](https://img.shields.io/badge/Cabbird%20SDK-ABI%20v1-brightgreen.svg)](https://github.com/CabbirdAP/Cabbird)
[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey.svg)](https://learn.microsoft.com/windows/)
[![License](https://img.shields.io/badge/License-AGPL--3.0--only-orange.svg)](https://www.gnu.org/licenses/agpl-3.0.html)

> [!IMPORTANT]
> **项目归档公告 / Project Archived**
>
> 鉴于上游父级项目 [Cabbird](https://github.com/CabbirdAP/Cabbird) 已正式归档，本项目即日起亦正式停止开发与维护，仓库已转为只读归档状态，后续不再更新维护。
>
> 本项目最初仅出于个人对底层架构、插件机制及软件工程的技术学习与研究目的而创建，全程开源且未涉及任何商业化或盈利行为。出于对相关软件版权方、运营方及用户协议的尊重，同时也为了避免项目被误用或用于违反第三方服务条款的场景，作者决定即日起终止一切后续开发与版本分发。
>
> 请勿将本仓库的历史代码用于任何商业用途，或用于违反相关软件用户协议及法律法规的场景。感谢此前所有关注与交流技术实现的开发者。

> [!IMPORTANT]
> **Notice: This repository has been permanently archived and is no longer actively maintained.**
>
> As the upstream parent project [Cabbird](https://github.com/CabbirdAP/Cabbird) has been archived, this repository has also been permanently archived and will receive no further updates or maintenance.
>
> This project was created solely for personal technical research and educational purposes regarding software architecture and plugin systems, with no commercial intent. Out of respect for the intellectual property and Terms of Service of relevant rights holders, all development and binary distributions have been discontinued effective immediately.
>
> Please do not use any historical code in this repository for commercial purposes or in any manner that violates applicable laws or third-party Terms of Service. Thank you for your understanding.

## ⚠️ 免责声明

> [!NOTE]
> **WorldExplorer** 与上游 [Cabbird](https://github.com/CabbirdAP/Cabbird) 均是面向研究、诊断与插件开发的技术学习工具，并非游戏官方支持的产品，使用风险自负，并请遵守所在地区的法律法规与游戏的用户协议。
>
> 日志、崩溃转储、Profile 数据与诊断包可能包含敏感信息，分享前请审查并脱敏。

---

**WorldExplorer** 是曾面向 [Cabbird](https://github.com/CabbirdAP/Cabbird) 平台开发的独立大世界探索导航插件（Plugin ID：`cabbird.world-explorer`）。

插件完全基于 **Cabbird 公开 C ABI v1** 与 **运行时 IL2CPP 元数据反射**实现，**无硬编码内存偏移、无 RVA 签名依赖、无代码 Hook**。以下内容仅作为历史技术实现与架构文档保留。

---

## 核心特性

- **全图增量扫描**：采用分帧预算式扫描（Game 域每帧限量处理，避免卡顿），一次性拉取当前整张地图的目标数据并在内存中即时筛选，无需因修改筛选条件而重复扫描。
- **多源融合与详细分类**：综合静态地图表、AOI 空间注册表、官方图鉴表与已加载交互对象，自动归类为 **解谜 / 宝箱 / 特殊拾取** 三大类及细分子类，并优先展示游戏内本地化名称。
- **服务器完成态屏蔽**：直接查询 `ServerMap.GetObjectServerCompleteState` 过滤已完成目标；触发快捷键传送前实时复检完成状态，自动跳过刚完成的点位，同时支持手动单点忽略与一键恢复。
- **自定义快捷键顺序导航**：通过 `cabbird.input` 绑定 **传送下一个 / 传送上一个 / 重新扫描** 快捷键（支持冲突检测与 `Esc` 取消 / `Backspace` 清除）；支持 **最近邻贪心路线 / 距玩家最近 / Map ID** 三种排序模式、可调落地高度偏移与到达后自动刷新 AOI。
- **配置持久化与本地化**：全部筛选状态、屏蔽子类、手动忽略点位、排序偏好与快捷键设置均经由 `cabbird.config` + `ConfigSaveQueue` 异步落盘；界面文案完整接入 `cabbird.localization`（`zh-CN`）。

---

## 分类体系

| 大类 | 数据来源 | 包含细分类别 | 说明 |
| :--- | :--- | :--- | :--- |
| **解谜** | `LocalMap`、`WorldAOIMgr`、`WorldInteractManager` | 谜题宝箱（`PuzzleChestItem`）、解谜可破坏物（`PlayableBreakableItem`）、解谜机关（`AOIItemPlayable`）、解谜物件（`AOIItem_PlayableObject`）、修复机关（`RepairWorldItemAction` / `ChangeUnitStateAction`） | 动态枚举 `EWorldObjectType` 中与解谜/玩法相关的类型并合并 AOI 节点 |
| **宝箱** | `LocalMap`、`WorldInteractManager` | 木宝箱、铁宝箱、银宝箱、金宝箱、敌群宝箱（`ChestEnemies`）、通用宝箱（`Chest`）、交互宝箱（`DirectSendMessageAction` / `SetWorldObjComplete` 等） | 排除仅作提示用途的 `ChestTipsAction` |
| **特殊拾取** | `LocalMap`、`TDWorldCollectingTable`、`WorldInteractManager` | 书籍（`PickUpBookAction`）、星芒（`PickupAstraxiomAction`）、特殊收集物（`Oculus`）、奇波蛋（`KiboEgg`）、图鉴收集物（按 `TDWorldCollectingType` 细分）、可破坏物（`BreakableItem`） | **已排除**普通采集物（`SimpleCollectionAction`）、矿石/敲击采集节点（`HitCollectionAction`）及未归类普通地图物品 |

> 所有细分类别均可在插件的「分类筛选」分页中按 `未完成/总数` 单独勾选或屏蔽。

---

## 架构与权限设计

### 项目结构

```text
Cabbird-explore/
├── CMakeLists.txt        # 独立构建入口（支持已安装 CabbirdSDK 或本地 Cabbird 源码树）
├── manifest.json         # Cabbird 插件清单（Schema v2，最小权限声明）
├── plugin.cpp            # 生命周期、配置持久化、快捷键管理、路线排序与三分页 UI
├── world_scanner.hpp     # Game 域增量扫描器与运行时反射分类器
└── locales/
    └── zh-CN.json        # 简体中文本地化目录
```

### 线程域与最小权限

严格遵循 Cabbird 插件线程域契约：
- **Lifecycle 域**（`Load` / `Start` / `Stop` / `Unload`）：查询宿主服务、注册配置 Schema、绑定/释放窗口与快捷键、清理 GC 句柄与落盘队列。
- **Game 域**（`Update`）：执行 `cabbird.unity.il2cpp` 增量扫描、服务器完成态复检、路线计算、AOI 刷新与传送请求提交。
- **Render 域**（`Draw`）：只读原子快照渲染三分页 UI，零 IL2CPP 调用、零阻塞 I/O。

插件仅申请最小必需权限，**不申请** `memory-read`、`memory-write` 与 `interop-hook`；游戏运行时服务（`cabbird.unity.il2cpp`、`cabbird.unity.player`、`cabbird.unity.player-teleport`）均声明为必需依赖，与 `Collectibles` 等内建插件一致——未注入游戏前宿主会将其保持在「等待服务」状态，待游戏运行时就绪后自动加载。

---

## 构建指南（历史参考）

### 环境要求
- Windows 10 / 11 (x64)
- Visual Studio 2022（含 MSVC C++20 工具链）
- CMake >= 3.22

### 方式一：配合本地上游 Cabbird 仓库构建

将上游主框架（已归档）克隆到本仓库根目录的 `Cabbird/`（已在 `.gitignore` 中忽略，互不干扰）：

```powershell
git clone https://github.com/CabbirdAP/Cabbird.git Cabbird
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config RelWithDebInfo
```

### 方式二：使用已安装的 CabbirdSDK 构建

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCabbirdSDK_DIR=C:/path/to/sdk/lib/cmake/CabbirdSDK
cmake --build build --config RelWithDebInfo
```

### 包校验

构建完成后，插件包输出至 `build/packages/WorldExplorer/`（包含 `plugin.dll`、`manifest.json`、`locales/zh-CN.json`），可使用 Cabbird 提供的工具校验清单与权限声明：

```powershell
.\Cabbird\.build\windows-vs2022\RelWithDebInfo\cabbird-plugin.exe validate .\build\packages\WorldExplorer
```

---

## 安装与使用

1. 将构建生成的 `build/packages/WorldExplorer` 整个目录复制到 Cabbird 运行目录的 `plugins/` 下（支持热加载）。
2. 在 Cabbird 插件管理界面启用 **探索导航（World Explorer）**。
3. 进入游戏地图后点击 **扫描地图** 获取当前地图全量点位。
4. 在 **分类筛选** 中按需勾选大类/细分类别、距离范围与完成态过滤规则。
5. 在 **快捷键与传送** 中点击绑定「传送下一个 / 传送上一个 / 重新扫描」快捷键，之后按一次快捷键即可传送至当前目标，再次按下自动跳过已完成目标并前往下一个点位。

---

## 许可证

本项目遵循 [AGPL-3.0-only](https://www.gnu.org/licenses/agpl-3.0.html) 协议开源。
