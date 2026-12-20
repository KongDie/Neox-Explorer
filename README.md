# NeoX Explorer

**XMoonB 的独立对象查看器** · Windows x64 · 单 DLL · MIT

[下载 v1.0.0](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.0.0) · [安装 XMoonB](https://github.com/KongDie/XMoonB/releases/tag/v3.0.0-preview.2) · [模组 SDK](https://github.com/KongDie/XMoonB/blob/main/SDK.md)

按 **F7** 打开或隐藏工具窗口。一个 `NeoxExplorer.dll` 提供对象树、检查器、接口查询、运行日志、命令控制台和插件列表。窗口使用原生 Win32 控件，无需安装 Qt 或额外的 Python 环境。

## 安装与升级

1. 关闭游戏，安装 [XMoonB 3.0 Preview 2](https://github.com/KongDie/XMoonB/releases/tag/v3.0.0-preview.2) 或兼容的更新版本。旧版本升级时请更新游戏目录的 `version.dll`，保留自己的 `loader.ini` 和 `config` 备份。
2. **从 Preview 1 升级时**，把以下六个旧插件移到 `plugin` 目录以外备份。保留其他模组。同名命令重复注册会使插件加载失败。
   - `tools.explorer.xmb.dll`、`tools.inspector.xmb.dll`、`tools.schema.xmb.dll`
   - `tools.console.xmb.dll`、`tools.log.xmb.dll`、`tools.plugins.xmb.dll`
3. 把 [NeoxExplorer-win-x64.zip](https://github.com/KongDie/Neox-Explorer/releases/download/v1.0.0/NeoxExplorer-win-x64.zip) 解压到游戏目录下的 **XMoonB 文件夹**。也可直接把 [NeoxExplorer.dll](https://github.com/KongDie/Neox-Explorer/releases/download/v1.0.0/NeoxExplorer.dll) 放进 `XMoonB/plugin/`。两种方式任选其一。
4. 启动后检查 `XMoonB/LogOutput.log`。看到 `[plugin] neoxexplorer 1.0.0 active` 和 `[neoxexplorer] F7 ready` 后，在游戏处于前台时按 F7。若仅安装此插件，框架会报告 `ready 1/1`。

```text
游戏主程序.exe
version.dll
XMoonB/
├── loader.ini
├── plugin/
│   └── NeoxExplorer.dll
└── LogOutput.log
```

Preview 1 暂时不能升级时，可移走六个旧工具后将本 DLL 重命名为 `neoxexplorer.xmb.dll`。Preview 2 能直接识别原文件名。停用时在 `XMoonB/config/disabled.txt` 单独写入一行 `neoxexplorer`，或在关闭游戏后移走 DLL。

## 使用窗口

| 操作 | 效果 |
| --- | --- |
| F7 / 窗口关闭按钮 | 显示或隐藏窗口，模组继续运行 |
| Ctrl+L / Enter | 聚焦命令栏 / 提交输入 |
| 左侧搜索、单击对象 | 筛选对象并读取其公开成员 |
| 双击可写字段或方法 | 填入命令，修改参数后按 Enter 确认 |
| 后退、前进 | 浏览检查历史 |
| 插件 → 切换下次启动 | 更新所选插件的禁用状态，重启后生效 |
| 日志筛选、清空 | 按来源或内容过滤，最多保留 2000 行 |

在命令栏可试用以下命令。

```text
objects
search neox
select neox
inspect neox
gameapi neox
plugins
logs neoxexplorer
```

检查器仅显示通过 XMoonB Game API 公开的对象。默认的 `neox` 节点包含引擎名称、线程 ID、Python 就绪与调度状态。场景、角色等数据需要对应游戏的适配器。只有宿主主动提供 Python 调试服务时，`py` 才可用。标准 NeoX 启动包不提供此服务。

## 常见问题

- **能看到日志却没有窗口**　确认加载的是新单 DLL，检查有无 `skipped`、`command unavailable` 或 `@error`。在游戏前台按 F7，部分键盘需按 Fn+F7。工具窗口独立于渲染画面，独占全屏下建议切换到无边框或窗口模式。
- **日志依然是原来的六个工具**　解压新版不会删除旧文件。请核对实际启动的主程序目录并移走上面列出的旧插件。
- **对象树只有一个节点**　窗口已工作，宿主还没有注册更多游戏对象。
- **想把窗口单独关掉**　可直接关闭窗口，也可从支持的宿主提交 `explorer.toggle`。

## 从源码构建

需要 Windows x64、Python 3.9+、w64devkit 的 `g++` 与 `windres`，以及 XMoonB 的公开 SDK。以下命令假设两个仓库在同级目录。

```bat
git clone https://github.com/KongDie/XMoonB.git
git clone https://github.com/KongDie/Neox-Explorer.git
cd Neox-Explorer
python build.py --sdk ..\XMoonB\sdk
```

产物位于 `out/`。构建只使用 SDK 头文件。插件导出一个 `nxe_query_v2`，资源标记及注册 ID 均为 `neoxexplorer`。窗口线程只接收复制后的文本记录，所有 Game API 操作都在宿主回调线程执行。

## 运行测试

先在相邻的 XMoonB 仓库运行 `build.cmd neox` 和 `build.cmd runtime`，再从本仓库运行 `python -B tests/verify.py ..\XMoonB`。测试使用本地构建的可信 ZIP 和临时模拟宿主，会短暂显示窗口。检查项包括原生线程、CPython 主线程、窗口 F7 消息、对象读写、命令、插件开关、重复 ID 及卸载。测试不启动游戏，实际前台按键和独占全屏行为需在目标宿主确认。

## 许可证

本项目整合自 [XMoonB](https://github.com/KongDie/XMoonB) 的六个工具组件，沿用 [MIT](LICENSE)，保留原始版权声明。发布包附带 [MinGW-w64 运行库声明](COPYING.MinGW-w64-runtime.txt)。仅在允许本地模组的宿主使用。
