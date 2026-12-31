# NeoX Explorer 1.3.1

**游戏内 ImGui 调试器 · 本机 MCP · Windows x64**

[下载 Windows x64 安装包](https://github.com/KongDie/Neox-Explorer/releases/download/v1.3.1/NeoxExplorer-win-x64.zip) · [单独下载 DLL](https://github.com/KongDie/Neox-Explorer/releases/download/v1.3.1/NeoxExplorer.dll) · [更新记录](CHANGELOG.md) · [DeepSeek 桌面端教程](docs/DeepSeek.md) · [Codex 和 MCP](docs/MCP.md)

**1.3.1 的变化**　[源码包](https://github.com/KongDie/Neox-Explorer/releases/download/v1.3.1/NeoxExplorer-source.zip) 已包含全部调试模块，准备好 XMoonB SDK 和工具链即可[自行构建](#源码与构建)。安装仍只需一个插件 DLL。宿主没有提供 `game_kernel` 时，其他数据源仍能启动。

适用于 XMoonB 3.0 Preview 1。在 **F7 → MCP** 填写端口、启动本机服务，AI 即可浏览对象、对比字段变化。服务和控制台授权每次启动都默认关闭。勾选 **Console access** 后选择执行权限，三档只影响通过 MCP 发出的控制台命令。

| F7 选项 | MCP 控制台行为 |
| --- | --- |
| **Review all** 完全受限 | 每条命令都要在 F7 点 **Approve once**。点 **Reject** 或 45 秒未批准，命令不会执行 |
| **Limited** 部分受限，默认 | 沿用 1.2.0 的规则。受限表达式可以直接运行，完整脚本需提交草稿后手动执行 |
| **Unrestricted** 完全不受限 | 点 **Enable unrestricted** 确认启用后，持有令牌的本机客户端可直接运行任意 Python，无需逐条审核。代码可以修改游戏状态和文件 |

AI 调用 `nxe_status` 后可从 `consoleMode` 查看当前档位。只有本机 F7 面板可以改档。切档会撤销待审命令并清空共享历史，无法撤销已执行的操作。三档下的 `nxe_console_draft` 都只提交草稿。[查看完整规则和使用示例](docs/MCP.md#控制台如何协作)。

NeoX Explorer 保留原版 ImGui 面板。用 **F7** 或 **Insert** 切换显示。左侧浏览场景和搜索对象，中间检查属性、方法和执行 Python，右侧查看日志。顶部可以临时开关 MCP、单独打开 Watch、恢复面板或重置布局。

![F7 的 MCP 面板显示三档控制台权限和等待批准的命令](docs/preview-mcp.png)

上图来自隔离的 DX11 测试宿主。场景和 Button 是测试对象，面板、检查器和 Python 返回值来自实际构建的插件。

## 安装与升级

1. 关闭宿主，把旧的 `NeoxExplorer.dll` 备份到插件目录外。已有 [XMoonB 3.0 Preview 1](https://github.com/KongDie/XMoonB/releases/tag/v3.0.0-preview.1) 的用户保留原有框架和配置。
2. 从 [v1.3.1 发布页](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.3.1) 下载文件，用 [SHA256SUMS.txt](https://github.com/KongDie/Neox-Explorer/releases/download/v1.3.1/SHA256SUMS.txt) 核对校验值。可单独替换 `XMoonB/plugin/NeoxExplorer.dll`，或把 `NeoxExplorer-win-x64.zip` 解压到 `XMoonB` 文件夹。回退时关闭实例并恢复备份。
3. 启动后等待第一帧 DX11 画面。按 **F7 / Insert** 切换显示。数据源就绪后顶部状态由 `Waiting` 变为 `Ready`。
4. 如需 AI 连接，点 **MCP → Start server**，参考 [MCP 接入指南](docs/MCP.md)。旧版 stdio 客户端配置需改用 Streamable HTTP。旧配置中的 `mcp=1` 和 `overlay=0` 不再生效。

```text
游戏目录/
├─ version.dll                       来自 XMoonB
└─ XMoonB/
   ├─ loader.ini                     来自 XMoonB
   ├─ NeoxExplorer/
   │  ├─ docs/DeepSeek.md            DeepSeek 桌面端配置
   │  └─ docs/MCP.md                 工具、授权与 Codex 设置
   └─ plugin/
      └─ NeoxExplorer.dll            唯一游戏内插件
```

**从 1.2.0 或 1.3.0 升级**　端口、令牌和九个 MCP 工具沿用原配置。启动实例后在 F7 手动开启服务。若客户端仍显示旧版工具说明，请重新连接并调用 `nxe_status`，确认版本为 `1.3.1`。面板和内置错误提示统一使用英文，游戏对象名和脚本输出保留原文。

**从旧版整合包升级**　保留原始脚本备份。框架提供唯一的 `version.dll`。插件不会从游戏目录读取旧脚本，安装包也不含散装脚本。旧整合包中的六个 `tools.*.xmb.dll` 属于旧桌面工具，若仍在插件目录可移至备份目录。请保留其他模组。

## 连接 DeepSeek 桌面端

1. 在 **F7 → MCP** 填写端口，点击 **Start server**。等到 **Listening** 后用 **Copy URL** 复制地址。
2. 在 DeepSeek Harness 打开 **插件 → 连接器 → 添加 MCP 服务器**。如果没有该标签，先在 **实验性插件** 中启用 **连接器**。
3. 将连接方式设为 **URL**，粘贴上一步的地址。认证选择 **Bearer 令牌**，再从 F7 用 **Copy token** 复制原始令牌填入。保存并点 **测试连接**，预期显示 9 个工具。
4. 只浏览对象时保持 **Console access** 关闭。需要逐条审核时打开该选项并选择 **Review all**。客户端自身的工具确认设置独立生效。

参阅[逐项填写示例、验证提示词和常见问题](docs/DeepSeek.md)。请妥善保管令牌，避免将其粘贴到对话或公开日志。

## 使用

- **Object Explorer** 中展开 `[UI] Running Scene`、3D 场景或管理器。底部 **Live** 默认开启。显示场景树时每 0.5 秒更新根节点和最多两个已展开分支，多个分支轮流更新。隐藏面板或切换到搜索页后暂停。超过 2000 个直接子节点的分支保留手动 **Reload children**。**Refresh** 仍会完全重载并清空选择。
- **Inspector** 显示所选对象的属性和方法。点击 3D 场景或管理器时只显示静态概览，不自动求值属性或调用方法。方法只有在手动点 **Call** 时执行。部分原生属性只显示名称或类型。可以通过控制台的 `sel` 访问当前对象。
- **Python Console** 中输入 `type(sel).__name__`，按 **Ctrl+Enter** 或点击 **Execute**。可查看返回值、打印输出和历史。
- **Watch** 监看变量与属性路径。**Log** 可筛选和复制日志。面板隐藏后点顶部相应按钮即可恢复。

控制台在宿主解释器里执行代码。修改属性、调用方法或运行脚本可能改变当前场景。只在获准调试的环境中执行可信代码。

## 兼容范围

- Windows x64、XMoonB ABI 2、Direct3D 11。启动服务需要 F7 面板，启动后可隐藏面板。
- 数据源需要宿主提供兼容的 Python 3 C API，以及 `cc`、`world`、`math3d` 和 `common_tools.timer.addRepeatTimer`。安装插件不需要另装桌面 Python、Qt 或 Visual Studio。
- `game_kernel` 可选。宿主未加载该模块时，控制台变量 `GK` 初始为 `None`，对象树不会列出依赖它的管理器和 Current World。宿主稍后加载模块时，下一次同步会重新读取可用入口。
- 插件沿用框架选中的引擎和 `loader.ini` 中的 `PythonModule`。当 `Python=off` 时只有面板可用。退出时停止绘制，原版 Python 定时器和渲染回调所需代码可能保留到进程退出。更新插件请重启宿主。
- 已在隔离环境测试 Python 主线程和原生工作线程两种启动方式。不同游戏的引擎模块、窗口消息和图形后端存在差异，尚未验证具体游戏版本。

### 从日志判断启动进度

打开 `XMoonB/LogOutput.log`，分别查看插件加载、第一帧和数据源启动情况。

| 日志片段 | 含义 |
| --- | --- |
| `neoxexplorer 1.3.1 active` | 框架已载入插件。若没有这行，检查 DLL 路径、重复插件和禁用列表。 |
| `MCP ready` | HTTP 服务已监听日志所示的本机地址。 |
| `MCP off` | 已关闭监听，旧会话失效。 |
| `Waiting for DX11 Present` | 等待 DX11 画面。一直停在这里时，先核对宿主渲染后端。 |
| `ImGui visible` 或 `ImGui hidden` | 已在 DX11 画面显示或隐藏面板。试按 Insert 可检查 F7 是否被占用。 |
| `Waiting for common_tools.timer` | 宿主定时器的回调对象仍为 `None`。带 `timer retry` 标记的构建会自动重试，间隔从 0.5 秒逐步增加到 5 秒。面板可继续使用，数据源保持 `Waiting`。 |
| `Explorer Python modules ready` | 已加载调试模块并注册引擎定时器。若出现导入错误，检查日志中的缺失模块。 |

`Python not pumping callbacks, using native worker` 表示框架切换了启动线程。此时仍可以通过原版引擎定时器处理对象树和控制台请求。

## 源码与构建

原版界面和数据接口位于 `src/overlay/`，`tests/original.sha256` 用于回归核对。`src/plugin.cpp` 通过 XMoonB 接收引擎就绪事件、管理资源和日志。框架和插件分别发布。

### 调试模块和宿主接口

[调试源码](https://github.com/KongDie/Neox-Explorer/tree/v1.3.1/src/_xmb_nxe) 按功能维护。构建时，`build.py` 校验每个文件，将各模块的 UTF-8 源码分别编入 DLL。`src/bootstrap.py` 在宿主现有解释器中为每个模块创建独立命名空间。所有处理器就绪后才注册定时器。模块源码可从 DLL 中读取，请勿在其中存放密钥。

| `src/_xmb_nxe/` 下的文件 | 职责 |
| --- | --- |
| `host.py` | 对接宿主场景、向量、定时器和可选管理器 |
| `state.py`、`values.py` | 对象标识、控制台上下文、分页和静态预览 |
| `hierarchy.py`、`inspector.py` | 根节点发现、展开页同步、对象搜索、属性检查与编辑 |
| `console.py`、`watch.py` | 控制台执行、结果快照和 Watch 路径读取 |
| `expressions.py`、`mcp.py` | 受限表达式、MCP 对象引用和命令调度，授权由 `src/mcp/` 处理 |
| `dispatch.py` | 注册定时器，处理面板请求并轮询 MCP 队列 |

宿主适配层只读取已加载的 `game_kernel`，尝试通过 `g_ui_mgr`、`g_world_mgr` 和 `get_current_world()` 找到对象入口。这些接口取决于具体宿主。原面板的 **Check GK.g_avatar** 示例只会填入控制台，需要手动执行，并依赖宿主提供对应字段。调试模块没有包含具体游戏的玩法、账号、协议或资源实现。

### 本地构建

将本仓库和 [XMoonB](https://github.com/KongDie/XMoonB/tree/v3.0.0-preview.1) 并排放置，使用 Windows x64、Python 3.10+ 和 w64devkit。把工具链的 `bin` 加入 PATH 后，在插件仓库运行以下命令。旧版的 `--core` 参数已移除。

```powershell
python -B build.py --sdk ..\XMoonB\sdk
```

输出位于 `out/NeoxExplorer.dll` 和 `out/NeoxExplorer-win-x64.zip`。安装包包含一个插件 DLL、文档和许可文件。

### 集成测试

运行集成测试需要可创建 DX11 设备的 Windows 环境。先在 XMoonB 仓库运行 `build.cmd neox` 生成框架包，再回到插件仓库运行以下命令。

```powershell
python -B tests/verify.py ..\XMoonB
```

测试仅在临时目录加载两个安装包。测试程序核对四个未改动的原版文件和每个模块的内容，确认 DLL 未携带旧版脚本资源，并覆盖模块加载失败回滚、可选管理器缺失和延迟加载。隔离的 DX11 窗口用于检查按键切换、缩放、停止绘制和控制台。模拟场景用于验证对象增删、改名、场景替换及选中 Active Scene 时跳过耗时属性。

MCP 测试在 F7 填入临时端口，检查端口占用、认证、会话、九个工具、三档授权、手动分享和停服。设置环境变量 `NXE_TEST_REVIEW_TIMEOUT=1` 可附加 45 秒审核超时测试。可选的客户端测试从独立的 `out/mcp-client-test` 目录加载 Python MCP SDK，运行插件不需要此依赖。

## 许可

本仓库公开源码采用 [MIT 许可证](LICENSE)。随包附有[第三方许可](THIRD-PARTY.txt)和 [MinGW-w64 运行库声明](COPYING.MinGW-w64-runtime.txt)。
