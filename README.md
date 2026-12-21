# NeoX Explorer

**游戏内 ImGui 调试器 · Direct3D 11 · Windows x64**

[下载 1.2.0 安装包](https://github.com/KongDie/Neox-Explorer/releases/download/v1.2.0/NeoxExplorer-win-x64.zip) · [单独下载 DLL](https://github.com/KongDie/Neox-Explorer/releases/download/v1.2.0/NeoxExplorer.dll) · [公开源码与校验值](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.2.0) · [XMoonB](https://github.com/KongDie/XMoonB)

NeoX Explorer 在游戏画面中显示原版 NXE 1.2 面板。用 **F7** 或 **Insert** 切换显示。左侧浏览场景和搜索对象，中间检查属性、方法和执行 Python，右侧查看日志。顶部可以单独打开 Watch、恢复面板或重置布局。

![原版 ImGui 面板在 DX11 测试宿主中展开 Running Scene、选中 Button 并运行控制台表达式](docs/preview.png)

上图来自隔离的 DX11 测试宿主。场景和 Button 是测试对象，面板、检查器和 Python 返回值来自实际构建的插件。

## 安装与升级

1. 关闭宿主，备份原有模组和配置。安装 [XMoonB 3.0 Preview 2](https://github.com/KongDie/XMoonB/releases/tag/v3.0.0-preview.2)。已有这个版本的用户可以直接更新插件。
2. 把 `NeoxExplorer-win-x64.zip` 解压到游戏目录下的 `XMoonB` 文件夹。也可只将 `NeoxExplorer.dll` 放进 `XMoonB/plugin/`。只需安装一份。
3. 启动后等待第一帧 DX11 画面。沿用原版默认显示的设置，按一次 **F7 / Insert** 隐藏，再按一次恢复。数据源初始化完成后，顶部状态由 `Waiting` 变成 `Ready`。

```text
游戏目录/
├─ version.dll                       来自 XMoonB
└─ XMoonB/
   ├─ loader.ini                     来自 XMoonB
   └─ plugin/
      └─ NeoxExplorer.dll            调试器的全部运行文件
```

**从 1.0.0 升级**　备份后替换同名插件。1.2.0 恢复游戏内 ImGui 版。旧版独立窗口仍保留在 [1.0.0 历史版本](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.0.0)。

**从旧版整合包升级**　保留原始脚本备份。由框架提供唯一的 `version.dll`，插件直接读取 DLL 内嵌的 `neox_explorer_core.py`。无需在游戏目录另放脚本。Preview 1 的六个 `tools.*.xmb.dll` 属于旧桌面工具，若仍在插件目录可移至备份目录。请保留其他模组。

## 使用

- **Object Explorer** 中展开 `[UI] Running Scene`、3D 场景或管理器。切换场景后按 **Refresh** 重取根节点。
- **Inspector** 显示所选对象的属性和方法。选中的对象也可通过控制台里的 `sel` 访问。
- **Python Console** 中输入 `type(sel).__name__`，按 **Ctrl+Enter** 或点击 **Execute**。可查看返回值、打印输出和历史。
- **Watch** 监看变量与属性路径。**Log** 可筛选和复制日志。面板隐藏后点顶部相应按钮即可恢复。

控制台在宿主解释器里执行代码。修改属性、调用方法或运行脚本可能改变当前场景。只在获准调试的环境中执行可信代码。

## 兼容范围

- Windows x64、Direct3D 11、XMoonB ABI 2。插件沿用原来的 DX11 渲染路径。DX9、DX12、Vulkan 和其他渲染后端未经支持验证。
- 数据源需要宿主提供兼容的 Python 3 C API，以及 `cc`、`world`、`math3d`、`game_kernel`、`common_tools.timer`。宿主须能调用 `addRepeatTimer`。安装插件不需要另装桌面 Python、Qt 或 Visual Studio。
- 插件沿用框架选中的引擎和 `loader.ini` 中的 `PythonModule`。当 `Python=off` 时只有面板可用。退出时停止绘制，原版 Python 定时器和渲染回调所需代码可能保留到进程退出。更新插件请重启宿主。
- 已在隔离环境测试 Python 主线程和原生工作线程两种启动方式。不同游戏的引擎模块、窗口消息和图形后端存在差异，尚未验证具体游戏版本。

### 从日志判断启动进度

打开 `XMoonB/LogOutput.log`，分别查看插件加载、第一帧和数据源启动情况。

| 日志片段 | 含义 |
| --- | --- |
| `neoxexplorer 1.2.0 active` | 框架已载入插件。若没有这行，检查 DLL 路径、重复插件和禁用列表。 |
| `Waiting for DX11 Present` | 等待 DX11 画面。一直停在这里时，先核对宿主渲染后端。 |
| `ImGui visible` 或 `ImGui hidden` | 已在 DX11 画面显示或隐藏面板。试按 Insert 可检查 F7 是否被占用。 |
| `Embedded neox_explorer_core.py ready` | 已接通原版提交与轮询接口。若出现导入错误，检查日志中的缺失模块。 |

`Python not pumping callbacks, using native worker` 表示框架切换了启动线程。此时仍可以通过原版引擎定时器处理对象树和控制台请求。

## 源码与构建

[原版面板和数据接口](src/overlay/)中的八个 `nxe_*` 文件按原始字节保存，[校验清单](tests/original.sha256) 用于回归核对。原版 DX11 部分拆至 [dx11.inl](src/overlay/dx11.inl)，[插件入口](src/plugin.cpp) 通过 XMoonB 接收引擎就绪事件、管理资源和日志。框架和插件分别发布。

**构建所需的外部文件**　公开仓库和源码 ZIP 不含 `neox_explorer_core.py`。原版 Python 核心只随预编译 DLL 分发，DLL 资源不提供保密保护。使用已发布的插件无需另找脚本。自行构建或运行集成测试需要单独持有原脚本，请将其保存在仓库外。

将两个仓库并排放置，使用 Windows x64、Python 3.10+ 和 w64devkit。把工具链的 `bin` 加入 PATH 后，在插件仓库运行以下命令，将 `--core` 换成自己的原始脚本路径。

```powershell
python -B build.py --sdk ..\XMoonB\sdk --core ..\private\neox_explorer_core.py
```

输出位于 `out/NeoxExplorer.dll` 和 `out/NeoxExplorer-win-x64.zip`。插件内嵌原始 Python 文件，ImGui、MinHook 和 C++ 运行库一起编入插件。

运行集成测试需要可创建 DX11 设备的 Windows 环境。先在 XMoonB 仓库运行 `build.cmd neox` 生成框架包，再回到插件仓库运行以下命令。

```powershell
python -B tests/verify.py ..\XMoonB --core ..\private\neox_explorer_core.py
```

测试仅在临时目录加载两个安装包。它核对八个面板及适配文件，并将外部脚本与 DLL 中的资源逐字节比较，检查按键前后画面像素、窗口缩放和停止绘制，并在模拟场景中点击原版界面、展开对象、读取属性和运行控制台。

## 许可

本仓库公开源码采用 [MIT 许可证](LICENSE)。随包附有[第三方许可](THIRD-PARTY.txt)和 [MinGW-w64 运行库声明](COPYING.MinGW-w64-runtime.txt)。
