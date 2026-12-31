# AITranslateIME 任务索引

规格见 [SPEC.md](../../SPEC.md)。每个任务在独立 `codex/` 分支与 worktree 中实施，完成报告必须列出测试、证据、剩余风险与后续验收。

| 任务 | 内容 | 状态 |
|---|---|---|
| [T01](T01-product-foundation.md) | 仓库、README 归属声明、根规则、安装路径透明度 | 已完成（本地检查） |
| [T02](T02-translation-core.md) | 实时翻译状态机、语言设置、云端请求与术语注入核心 | 已完成（本机 C++/Python 测试） |
| [T03](T03-settings-and-terms.md) | AI 翻译设置模块、行业词汇数据与设置页入口 | 部分完成（配置/页面/只读预览已写，待 Windows 编译与补齐交互） |
| [T04](T04-windows-live-flow.md) | TSF 选区/按键隔离、下拉与云端异步接入、原位替换 | 已实现；Windows x64/Win32 编译通过，待实机人工验收 |
| [T05](T05-windows-acceptance.md) | Windows CI 构建、实机回归、Dota 2 人工验收、安装迁移演练 | Dev 构建与打包门禁通过；真机与游戏人工验收待测 |
| [T06](T06-playchat-draft-flow.md) | PlayChat 风格草稿、多语种下拉与提交后透传修正 | 已实现；Windows 构建验证中，待实机验收 |

T01/T02 已完成；T03 剩余的连接测试/模型列表与可搜索词表留到后续提交。T04 的真实接线已完成，但须等记事本、Chromium 与游戏的实机记录后才算完成；T05 的 CI 构建不等于游戏内验收。
