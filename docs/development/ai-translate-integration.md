# 实时翻译：Windows 接入设计

本文记录已接入的 M2 实时翻译链路。上游组合、候选与上屏仍由原路径计算；`engine/`、
`server/src/typing/` 和候选排序不依赖翻译模块。

## 1. 原文提交与选区

1. TSF 仅在 `[ai_translate] enabled = true`、Server 已协商 `FanyImeProtocol::AiTranslation`、
   当前确有 composition、字段不是密码/PIN 且原有候选与延迟键队列没有冲突时记录即将上屏的文本。
2. `_TerminateComposition` 在组合结束后读取已提交范围，核对文档回读与上屏文本（允许上游中英文
   加空格策略添加一个边界空格）。`Context::SetSelection` 把该范围设为真实文档选区，并保留一个
   独立的 `ITfRange` 锚点核对日后位置；只比较文字不足以排除“同字段别处恰好选中了相同文字”。
3. `TranslationFlow::OnCommit` 的上下文来自同一次 TSF 提交：`client_id`、焦点 token、组合代次与
   原位范围。翻译不会在按键预编辑阶段触发。

## 2. 按键边界

- `OnTestKeyDown` / `OnKeyDown` 在进入原 IME 分类器前检查翻译态。只有本实例持有选区时才消费裸
  `Enter / Up / Down / Esc`。组合、候选、延迟键屏障和带修饰键的按键继续走上游路径。
- `SourceSelected`：裸回车打开语言列表并发起一次批量请求；Esc 折叠选区并结束。
- `PickerOpen`：上下循环移动高亮，不重复请求；Enter 在译文已到时立即替换，未到时进入 `Applying`。
- `Applying`：重复 Enter 与方向键被消费，不重复提交；Esc 取消。
- 其他键或和弦先同步折叠选区，再把原键交给宿主。这样继续打字是追加，不会覆盖已提交前缀。
- 确认替换是同步 `ITfEditSession` 写操作；替换成功并折叠选区后，状态与代次已经回到 `Idle`，
  紧接着的下一次回车才会交给宿主。写失败时只有原范围、原文和焦点仍完全匹配才恢复
  `SourceSelected`，避免误把回车发给游戏。

## 3. 语言下拉

语言列表是 TSF UI 线程拥有的无激活 Win32 顶层小窗（`CAiTranslatePicker`），靠近插入符显示，
只包含语言项。它不抢焦点，不向宿主注入按键，也不进入输入引擎。加载、就绪和失败通过底部状态
文字显示。

该实现让普通 Win32、Chromium、WinUI 和窗口化游戏使用同一条 TSF 内路径。它不依赖 Server 候选窗，
因此 UILess 游戏不会获得宿主自绘的语言候选列表；全屏独占、反作弊以及 Dota 2 聊天框是否显示该
顶层窗必须在目标机人工验收。

## 4. 请求与响应

- TSF 将原文 UTF-16 快照按每包 127 个码元写入 Main `AiTranslateRequest`。`request_id` 是
  `TranslationFlow` 代次，`keycode` 是分片索引，`modifiers_down` 是总分片数。上限 8192 UTF-8
  字节对应最多 65 包。旧 Server 不协商能力位，TSF 不发新事件。
- Server 的 Main 读取线程只重组原文并投递后台任务；`AiTranslate::RealtimeService` 单独执行
  DPAPI 解密后的配置读取、Dota 2 术语匹配、请求构造与网络 I/O，绝不阻塞按键线程。
- 网络成功后将全部已启用语言编码为带显式 UTF-16 长度的载荷；`engine/contracts/ai_translate_pipe.h`
  将其分成最多 64 个 Worker `AiTranslationResult` 帧。旧 DLL 不协商能力位，Server 不发新帧。
- 后台任务捕获提交时的 `client_id` 与 activation epoch；焦点换人后 Server 路由拒绝旧结果。
  TSF 仍再核对请求代次、活动上下文、组合代次、原文、原位范围与敏感字段，全部通过才写文档。

## 5. 数据与失败

- `industry/game/dota2.tsv` 由安装包放到 `<data_dir>/industry/game/`。Server 每次请求读取并只把
  原文命中的术语加入提示词；基础翻译不会因术语文件缺失而不可用，也不改变候选排序。
- API Key 只在 Server 配置层解密，TSF 只读取 `[ai_translate]` 的 `enabled` 与 `languages`，从不
  接触密钥。日志与发布记录不包含原文或译文。
- 云端未配置、网络失败、无效 JSON、缺语种、空译文和超长结果都只显示状态并保留原文选区，可以
  Esc 取消或再次 Enter 重试。M2 的本地后训练模型仍是禁用占位。

## 6. 必测场景

1. 记事本、Win32 EDIT、Chromium 与 WinUI：输入中文，回车选词后原文被选中；裸回车打开列表；
   下键选 French，回车替换；下一次回车到宿主；选词后继续打字是追加。
2. 打开列表后 Alt+Tab、点击另一输入框、移动选区、修改原文、切换组合或密码字段，迟到结果不改
   任何文档。
3. 未配置密钥、拒绝请求、返回坏 JSON、缺语种和超时都保留原文；Esc 取消后下一次回车属于宿主。
4. 窗口化/无边框 Dota 2 仅做人工验收，禁止自动化向带反作弊的游戏发键。
