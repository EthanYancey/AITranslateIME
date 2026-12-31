# 实时翻译：Windows 接入设计

本文只记录尚未接入的 T04 落点。当前仓库已经落地的是 `server/src/ai_translate/` 纯状态机、云端请求契约、`[ai_translate]` 配置持久化和设置页；在 T04 完成前，安装包里的输入按键仍走上游原路径。

## 1. 提交后选区

1. Server 在 `server/src/ipc/event_listener.cpp` 的统一上屏出口 `SendCurrentDataToClient` 识别普通 `Normal / CommitExactText / NormalVerbatim`，仅当 `ai_translate.enabled`、没有组合冲突、非敏感字段且文本长度不超过 `kMaxRealtimeSourceBytes` 时进入翻译流。
2. Server 把原文 UTF-8 快照、`client_id`、`activation_epoch`、`focus_token`、`composition_epoch` 交给 `AiTranslate::TranslationFlow::OnCommit`。上下文字段必须来自同一焦点会话，不能重新读取当前前台窗口来猜。
3. TSF 通过 `HostSettingsSnapshot` 新增的发送开关知道功能已启用。原文落盘后，在同一个 `ITfEditSession` 内把插入后的 `ITfRange` 起点向左移动原文长度并将该范围设为选区。选区失效或焦点迁移时调用 `TranslationFlow::Invalidate`。

## 2. 按键边界

- `OnTestKeyDown` / `OnKeyDown` 仅在本 TSF 实例持有原文选区时，对裸 `Enter`、`Up`、`Down`、`Esc` 返回 eaten。
- 正常组合、候选列表、带 Shift/Ctrl/Alt/Win 的组合键不进入翻译键路由。
- 用现有 Main Pipe `KeyEvent` 携带新的只追加 flag；Server 收到 flag 时直接交给 `TranslationFlow::OnKey`，不进入 `typing::Interpret*`，也不发送普通 `CommitExactText` 回复。
- 交给宿主的回车必须发生在状态回到 `Idle` 之后的下一颗键；不能在确认译文的那颗键上同时向宿主发送回车。

## 3. 下拉与云端结果

- Server 在 `ShowPicker` 时用现有候选窗发布机制绘制普通宿主的语言页；UILess 主机构造 `FanyImeUiLessPage::Format(preedit, page, selection, generation)` 并通过 worker pipe `UiLessCandidatesChanged` 投递。
- 同一时刻启动一次后台请求。请求体使用 `AiTranslate::BuildRealtimeTranslationRequestJson`，发送前用 `AiTranslate::MatchIndustryTerms` 从随包 `industry/game/dota2.tsv` 注入命中的 Dota 2 术语。
- 响应回到 worker 线程后，先做 `ParseRealtimeTranslationResponse`，再把 generation 与当前流状态交给 `OnTranslationsReady` / `OnTranslationFailed`。网络回调不得直接操作窗口或写宿主文本。
- 结果用 worker pipe 的新只追加 opcode 送到 TSF。TSF 在新的 `ITfEditSession` 内校验 `focus_token`、当前选区文本逐字等于原文快照、generation 一致以及非敏感字段，全部通过后才 `SetText` 并折叠选区；任一失败丢弃，不修改任何文本。

## 4. 资源与能力协商

- 新协议 opcode 与 flag 只追加，TSF 握手能力位确保旧 Server 不会发送新帧、旧 DLL 不会收到无法处理的帧。
- `industry/game/dota2.tsv` 由 `installer/Prepare-PackageFiles.ps1` 随完整包放到 `<data_dir>/industry/game/`；安装器名单 `IsShippedAppDataItem` 已包含 `industry`。
- 云端请求沿用 `[network]` 代理配置，超时、取消与错误只进入下拉状态文案，不写配置或日志正文。

## 5. 必测场景

1. 启用开关后，原文确实被选中；`Esc`、鼠标移动、失焦、换窗口分别使旧响应失效。
2. 普通宿主与 UILess 宿主都能显示语言列表与高亮。
3. 验证 A2–A6 在真实 TSF 路径上成立，而不只是纯 C++ 单测通过。
4. 记事本、Chromium 文本框和 Win32 EDIT 回归；Dota 2 只做人工验收，禁止自动化向带反作弊的游戏发键。
