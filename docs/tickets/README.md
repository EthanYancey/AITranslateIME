# AITranslateIME 任务索引

规格见 [SPEC.md](../../SPEC.md)。每个任务在独立 `codex/` 分支与 worktree 中实施，完成报告必须列出测试、证据、剩余风险与后续验收。

| 任务 | 内容 | 状态 |
|---|---|---|
| [T01](T01-product-foundation.md) | 仓库、README 归属声明、根规则、安装路径透明度 | 实施中 |
| [T02](T02-translation-core.md) | 实时翻译状态机、语言设置、云端请求与术语注入核心 | 实施中 |
| [T03](T03-settings-and-terms.md) | AI 翻译设置模块、行业词汇数据与设置页入口 | 待实施 |
| [T04](T04-windows-live-flow.md) | TSF 选区/按键隔离、Server 下拉与云端异步接入、UILess 宿主 | 待实施 |
| [T05](T05-windows-acceptance.md) | Windows CI 构建、实机回归、Dota 2 人工验收、安装迁移演练 | 待实施 |

M1 目标是完成 T01 与 T02，并为 T03 准备可编译接口；T04/T05 在 Windows 工具链与人工验收完成前不得标记为完成。
