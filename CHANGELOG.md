# NeoX Explorer 更新记录

## [1.3.1](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.3.1)

- 将对象树、检查器、控制台、Watch、MCP 等功能拆为 10 个可单独维护的模块。仓库和源码包均可配合 XMoonB SDK 构建，无需另找配套脚本。详见[模块说明与构建步骤](README.md#源码与构建)。
- 移除旧版整份脚本资源和 `--core` 参数。每个模块单独加载，报错时可定位到模块和行号。安装仍只需 `XMoonB/plugin/NeoxExplorer.dll`。
- `game_kernel` 改为可选。未加载时不再为它等待，宿主稍后提供管理器时可在对象树中显示。
- 保留原版 ImGui 面板、F7 / Insert 快捷键和 MCP 三档授权。升级时关闭实例，备份并替换 DLL 即可，原有端口、令牌和客户端配置可继续使用。
- 在隔离 DX11 宿主中验证了两种启动方式、场景切换、控制台、Watch、MCP 授权及官方 Python MCP SDK。具体游戏和 DeepSeek 桌面端仍需实机验证。

## [1.3.0](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.3.0)

### 从 1.2.0 升级

关闭实例，将旧 DLL 备份到插件目录外，替换 `XMoonB/plugin/NeoxExplorer.dll` 即可。保留原有 XMoonB 和 MCP 客户端配置。重新启动后在 F7 开启服务，用 `nxe_status` 确认版本。控制台权限默认关闭。

### MCP 控制台和界面

- 在 **F7 → MCP → Console access** 下新增 **Review all**、**Limited** 和 **Unrestricted** 三档权限。每次重新授权默认使用 **Limited**。
- **Review all** 逐条显示待运行的 Python 代码和目标，允许单次批准、拒绝和 45 秒超时。等待期间可继续浏览对象。**Unrestricted** 需在本机明确启用，随后可以直接执行完整 Python。切档、撤销权限或停服会取消待审命令。
- `nxe_status` 新增 `consoleMode`。沿用原来的九个工具和连接配置。草稿始终需要手动执行，客户端无法自行切换权限。
- F7 的档位、审核提示和场景错误提示统一使用英文。保留对象、脚本和输出的原始语言。详见 [MCP 使用说明](docs/MCP.md) 和 [DeepSeek 教程](docs/DeepSeek.md)。

### 验证范围

在 Windows x64 隔离宿主验证了 F7 单次批准、拒绝、45 秒未审核自动取消、客户端取消、切档撤权、免审核脚本及停服重启。两种启动模式和官方 Python MCP SDK 测试均已通过。实际游戏与 DeepSeek 桌面端的端到端联调仍待验证。

## [1.2.0](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.2.0)

### 从 1.0.0 升级

- 关闭测试实例，将旧插件备份到插件目录外，再替换 `XMoonB/plugin/NeoxExplorer.dll`。继续使用 [XMoonB 3.0 Preview 1](https://github.com/KongDie/XMoonB/releases/tag/v3.0.0-preview.1)。框架、`version.dll` 和原有模组无需调整。
- 本次正式发布合并了 1.0.1 和 1.1.0 本地测试版中的功能。使用过 1.1.0 的用户请将 stdio 注册改为 HTTP，旧的 `NeoxExplorerMcp.exe`、`mcp=1` 和 `overlay=0` 不再生效。

### 对象树和检查器

- 新增默认开启的 **Live**。显示场景树时，每 0.5 秒刷新根节点及最多两个展开的分支。插入、改名、重排、删除和场景替换会同步到树中。超大分支仍提供手动刷新。
- 在点击 3D 场景或管理器时使用静态预览，跳过可能阻塞的属性求值、方法调用和对象字符串化。Python 请求移出绘制回调，降低渲染线程等待解释器的风险。

### MCP 和控制台

- **F7 → MCP** 提供本机 HTTP 服务、端口选择、令牌管理和 Codex 配置复制功能。首次默认端口为 `17891`，只监听 `127.0.0.1`。服务和控制台授权每次启动都关闭。
- 提供 6 个连接与对象工具，以及 3 个单独授权的控制台工具。可直接计算受限表达式，提交完整脚本草稿供本地审核，或读取主动分享的输出。
- 新增 [DeepSeek 桌面端接入教程](docs/DeepSeek.md) 和 [MCP 工具与 Codex 配置说明](docs/MCP.md)。

### 验证范围

Windows x64 隔离宿主测试覆盖 DX11、F7、对象变更、模拟场景检查、端口冲突、认证、令牌轮换、控制台授权和官方 MCP Python SDK。各游戏提供的 Python 模块、计时器和渲染后端不同，具体兼容性以实际环境为准。

## [1.0.0](https://github.com/KongDie/Neox-Explorer/releases/tag/v1.0.0)

原版 ImGui / DX11 调试器独立为 XMoonB 插件，提供 F7 面板、对象树、检查器、Python 控制台、Watch 和日志。
