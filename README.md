# EnvoyIME

EnvoyIME 是以开源输入法水杉（msime-windows）为基座的 Windows 10 / 11 实时翻译输入法。它保留水杉原有的拼音、双拼、五笔、注音、日语、词库、皮肤与本地优先能力，并在其上增加“输入原文 -> 选目标语言 -> 用译文替换选区”的连续输入流程。

> **当前版本：v0.9.4。** 项目与仓库品牌已统一更名为 EnvoyIME。选中的中文先保留为 Server 草稿与 TSF 未提交预编辑，候选浏览沿用原水杉路径；草稿中可输入标点、用 Backspace 删除并继续输入下一段；草稿完成后的下一颗裸回车打开多语言下拉，每个目标语言行显示实际译文或加载动画，确认后只向宿主提交最终译文，下一次回车交还宿主。安装器自动信任随包构建证书，全新 Windows 只运行安装器即可；不再需要手工导入证书或运行 PowerShell。设计见 [Windows 接入说明](docs/development/ai-translate-integration.md)，下载与验收步骤见 [v0.9.4 发布说明](docs/releases/v0.9.4.md)。

## 跨平台进度

- **Windows v0.9.4**：当前仓库已更名为 `EnvoyIME-Windows`；v0.9.4 为 EnvoyIME 品牌构建，保留 v0.9.3 的草稿标点/Backspace 与逐语言译文进度修复，真实 Edge/Chromium 16/16 通过。macOS 同步修复已合入 `EnvoyIME-MacOS` 主分支。
- **macOS v0.9.0**：独立仓库 [EnvoyIME-MacOS](https://github.com/EthanYancey/EnvoyIME-MacOS)，已对齐草稿、多语种下拉、AI 翻译设置与 Dota 2 行业词表能力，并在 macOS 本机 TextEdit 完成实机闭环验收。共享契约与宿主差异见 [跨平台对齐说明](docs/development/cross-platform-parity.md)。

## 基座与声明

1. 本项目基座为上游的水杉输入法 [msime-windows](https://github.com/metasequoiaime/msime-windows)。原 README 见 [README.upstream.md](README.upstream.md)。英文原版见 [README.upstream.en.md](README.upstream.en.md)。
2. Dota 2 及其英雄、物品名称归 Valve 所有，本项目与 Valve 无关。

上游水杉输入法及本项目均遵循 GPL-3.0，见 [LICENSE](LICENSE) 与 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。`README.upstream.md`、`README.upstream.en.md` 与 `docs/development/upstream-collaboration-rules.md` 保留上游原文，便于核对来源与义务；产品行为以本仓库 [SPEC.md](SPEC.md) 为准。

## Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Status:** The SignPath Foundation application for this public GPL-3.0 fork was submitted on 2027-01-01; SignPath acknowledged receipt the same day and will review it within the next few business days. Releases up to v0.9.4 use the development-build self-signed certificate path; releases will be marked as SignPath-signed only after the SignPath project is approved and configured.
- **Authors / committers / reviewers:** [EthanYancey](https://github.com/EthanYancey).
- **Release manager / SignPath approver:** [EthanYancey](https://github.com/EthanYancey), the sole repository owner and approver.
- **Privacy policy:** [PRIVACY.md](PRIVACY.md).
- **Full policy and signed-file list:** [docs/code-signing-policy.md](docs/code-signing-policy.md).

## 目标体验

- **保留默认输入能力。** 实时翻译关闭时，水杉原有输入、候选、翻页、上屏和快捷键行为不变。
- **原文进入可替换选区。** 开启实时翻译后，完成一次候选上屏时，刚写入的原文由 TSF 选区圈住，并绑定当前焦点与文本范围。
- **回车只做当前状态的事。** 组合期回车仍是原来的选候选/上屏；上屏后的裸回车打开目标语言下拉；下拉中按上/下切换，再按回车确认译文；译文替换完成后的下一次回车才回到聊天框等宿主程序。
- **旧结果不能串窗口。** 每个翻译任务携带客户端、激活代次、焦点令牌、组合代次和原文快照。应用焦点、输入框或选区原文变化后，迟到结果作废。
- **云端与本地分开。** 设置页在“词库”下方新增“AI 翻译”：云端模块使用 OpenAI 兼容接口，API Key 沿用本机 DPAPI 保护；本地后训练模型先提供说明与稳定接口，不在首版下载或推理。
- **行业词库独立管理。** 词库页新增“行业词汇”，首期面向游戏行业的 Dota 2 术语；与通用词表的优先级和调权策略留待投产前确认。

## 平台与安装边界

支持平台与水杉 Windows 端一致：Windows 10 / Windows 11，安装包同时提供 x64 与 32 位组件。

安装程序需要遵守 Windows TSF 与 `uiAccess` 的目录约束：

- TSF 文本服务 DLL 安装到 `%SystemRoot%\System32\IME\MetasequoiaIME\<版本>`，32 位组件安装到对应 `SysWOW64` 路径；
- 常驻 Server、设置程序等程序本体安装在 `%ProgramFiles%` 下的受信任目录；
- 词库、用户配置、行业词汇、模型与日志所在的**用户数据目录**由用户在安装时选择，可放到其他磁盘，升级与卸载按既有标记规则迁移或保留。

安装向导会明确显示固定程序目录及原因，并把可修改的数据目录与不可自由移动的 TSF DLL 分开说明。细节见 [安装与数据路径说明](docs/guide/installation.md)。

## 当前代码入口

| 内容 | 位置 |
|---|---|
| 产品行为、状态机、安全边界与验收标准 | [SPEC.md](SPEC.md) |
| 分阶段任务与完成状态 | [docs/tickets/README.md](docs/tickets/README.md) |
| 可移植翻译流程核心 | `server/src/ai_translate/` |
| Dota 2 行业词汇数据 | `resources/industry/game/dota2.tsv` |
| 原生 Windows 输入基座与设置界面 | `windows/`、`server/`、`engine/`、`ui/` |
| 上游原版构建说明 | [README.upstream.md](README.upstream.md) |

## 本地验证

```bash
node scripts/check-agent-docs.mjs
python3 -m unittest discover -s tests -p 'test_aitranslate.py'
bash scripts/test-aitranslate-portable.sh
bash scripts/check-structure.sh
```

Windows 组件仍按上游说明用 CMake/Ninja 构建；真实 TSF 按键、选区替换和 Dota 2 窗口行为必须在 Windows 真机或项目 Windows CI 验证，macOS 上的单元测试不能替代该项证据。
