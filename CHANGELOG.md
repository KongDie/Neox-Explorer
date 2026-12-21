# NeoX Explorer 更新记录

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
