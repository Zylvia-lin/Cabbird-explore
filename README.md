# WorldExplorer（探索导航）

面向 [Cabbird](https://github.com/CabbirdAP/Cabbird) 的独立大世界探索导航插件（纯公开 C ABI v1 + 运行时 IL2CPP 反射，无硬编码 RVA/偏移）。

## 功能
- **全图扫描与详细分类**：扫描当前地图的 **解谜**（谜题宝箱、解谜可破坏物、AOI 解谜机关/物件、修复机关）、**宝箱**（木/银/铁/金/敌群/通用/交互宝箱）与 **特殊拾取**（书籍、星芒、奇波蛋、特殊收集物、图鉴收集物、可破坏物；已排除普通采集物与矿石）。
- **屏蔽已完成与自定义筛选**：通过 `ServerMap.GetObjectServerCompleteState` 过滤已完成点位，支持按大类/细分类别、距离、关键词、未知状态及手动忽略列表筛选，并通过 `cabbird.config` 持久化配置。
- **自定义快捷键顺序传送**：支持自定义绑定「传送下一个 / 传送上一个 / 重新扫描」快捷键，支持最近邻路线、距玩家最近与 Map ID 排序，传送前实时复检完成态自动跳过已完成目标，并支持到达时刷新 AOI。

## 构建方法

### 1. 拉取（或更新）上游 Cabbird 框架
将官方仓库克隆到本仓库根目录下的 `Cabbird/`（已在 `.gitignore` 中忽略，互不干扰）：

```powershell
git clone https://github.com/CabbirdAP/Cabbird.git Cabbird
```

后续原仓库更新时直接拉取即可：

```powershell
git -C Cabbird pull
```

### 2. 编译独立插件包

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config RelWithDebInfo
```

也支持直接使用已安装的 `CabbirdSDK`：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCabbirdSDK_DIR=C:/path/to/sdk/lib/cmake/CabbirdSDK
cmake --build build --config RelWithDebInfo
```

构建产物位于 `build/packages/WorldExplorer/`（包含 `plugin.dll`、`manifest.json`、`locales/zh-CN.json`），将整个目录复制到 Cabbird 的 `plugins/` 目录即可热加载。
