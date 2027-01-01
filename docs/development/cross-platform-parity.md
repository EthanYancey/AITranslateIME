# EnvoyIME 跨平台对齐说明

EnvoyIME 的 Windows 与 macOS 仓库共享同一份产品交互契约，各自实现平台宿主。

## 共享契约

- 候选回车、打开翻译下拉回车、确认译文回车、宿主发送回车互不混淆。
- 实时翻译总开关默认关闭；关闭时保持各自上游输入法行为。
- 默认目标语言顺序为 en, fr, ru, de, ja, ko，支持多语种配置与循环选择。
- 翻译草稿与请求绑定客户端、焦点、原文和代次；焦点/原文变化后旧结果不可写入。
- 词库新增只读游戏行业 Dota 2 术语；术语进入翻译提示词约束，词表优先级与候选调权暂不决定。
- 设置中在词库下方提供 AI 翻译模块：云端 OpenAI 兼容接口可用，本地后训练模型为禁用占位与说明。
- Dota 2 及其英雄、物品名称归 Valve 所有，本项目与 Valve 无关。

## 平台边界

| 能力 | Windows（本仓库） | macOS（EnvoyIME-MacOS） |
|---|---|---|
| 宿主 | TSF DLL + Server | InputMethodKit 原生宿主 + 共享 Rust 引擎 |
| 未提交草稿 | Server DraftSession + TSF composition | IMK markedText + 会话草稿层 |
| 多语种下拉 | TSF 候选窗/无激活窗 | 非激活 NSPanel 浮层 |
| 云端请求 | Server OpenAI 兼容客户端 | Rust Host API 构造/解析 + NSURLSession 有界传输 |
| 行业词表 | resources/industry/game/dota2.tsv | 同源 resources/industry/game/dota2.tsv |
| 设置 | 原生 Windows 设置页 | 原生 SwiftUI「更多设置」页 |

## 当前验收状态

- Windows：v0.9.2 起安装器自动信任随包证书，不再需要手工 PowerShell；v0.9.3 修复草稿标点/Backspace 并让语种下拉逐语言显示译文与加载动画，真实 Edge/Chromium TSF 闭环 16/16 通过；v0.9.4 为 EnvoyIME 品牌构建（仓库与安装器显示名统一更名），见 [v0.9.4 发布说明](../releases/v0.9.4.md)。macOS 已在 `EnvoyIME-MacOS` 主分支同步逐语言译文行与 pulse 动画，并通过本地会话/面板测试；Windows 11 真机与 Dota 2 人工验收仍需单独记录，自动化结果不替代游戏内验收。
- macOS：v0.9.0 已在 macOS 本机完成真实输入法注册与 TextEdit 闭环验收，详见 macOS 仓库 [实现与验收记录](https://github.com/EthanYancey/EnvoyIME-MacOS/blob/main/docs/EnvoyIME-MacOS.md)。
