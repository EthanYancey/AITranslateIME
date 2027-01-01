# 实时翻译：Windows 接入设计

v0.9.0 起采用 **输入法草稿 → 语种下拉 → 仅在确认后向宿主提交译文** 的链路；v0.9.1 修复 Windows
候选态裸回车没有进入“选中当前高亮汉字”链路的问题。旧 v0.8
先在宿主文档提交中文、再尝试圈选替换的方案已停用；新 TSF 不再声明旧 `AiTranslation` 能力位。

## 1. 为什么改

宿主文档是游戏或聊天框的权威输入。先提交中文再维护一个跨按键存活的选区，会受到宿主选区、组合、
焦点和预编辑实现差异影响。选候选阶段必须保持水杉原有候选链原样，不能把“选择中文候选”当成
“翻译完成”。

## 2. 选候选：Server 草稿，不写宿主

1. 新 TSF 协商 `AiTranslationDraft`。Server 仅在 `[ai_translate] enabled=true`、非敏感字段且该
   客户端已协商时启用草稿路径。
2. 原水杉输入、候选查询、排序、翻页与学习保持不变。候选上屏时，Server 在
   `SendCurrentDataToClient` 拦截 `Normal / CommitExactText / NormalVerbatim`，把选中的中文段
   追加到 `AiTranslate::DraftSession`，清除本轮普通输入会话，但不清空草稿。
3. Server 用现有 `CompositionRestored` 回复把草稿作为未提交组合交还 TSF。宿主只看到输入法
   预编辑，不会收到每段中文的正式提交。下一轮拼音继续在此前草稿之后组词。
4. TSF 在协商草稿能力时把候选态回车交给读取 Server 回复的 finalize 路径，而不是本地直接提交
   原始拼音，但只在 `ai_translate.enabled=true` 时这样做。Server 在 AI 草稿开启、客户端已协商且
   当前有候选时，把候选态裸回车映射为“提交当前高亮候选”；Shift/Ctrl/Alt 组合与关闭/未协商时
   仍保留水杉原行为。v0.9.1 同时覆盖同步与延迟按键分类路径，回归测试会先把高亮移到第二个候选
   再按回车，确认提交的是高亮项而不是固定第一项。

## 3. 语种下拉与确认

- 当草稿已存在且当前拼音缓冲为空时，下一颗裸回车由 TSF 消费并打开语言列表，同时异步请求
   `[ai_translate] languages` 的全部译文。首项仍是出厂 English。
- `PickerOpen` 中上下键循环高亮，不重复请求；Enter 在译文已到达时立即确认，未到达则进入
  `Applying` 并等待。Applying 中重复 Enter 或方向键只消费，不重复写文档。Esc 关闭下拉并保留草稿。
- 确认目标语言后，TSF 在同步 `ITfEditSession` 中再次核对客户端、焦点 token、组合代次、空 raw
  缓冲以及草稿全文。校验通过才把组合预编辑替换成目标译文并完成提交。宿主此时才收到最终文本。
- 提交成功后 TSF 发 `AiTranslateDraftCommitted`，Server 只清除同客户端、同 activation 的草稿。
  因此下一颗回车状态为 `Idle`，原样交给聊天框，也就是游戏的发送键。
- 下拉打开时继续输入普通字符会取消本次请求并继续编辑同一草稿；迟到回复代次不匹配而丢弃。
  Esc 在无下拉时取消并清空草稿。失焦、文档结束或原文改变后旧代次同样失效。

## 4. 请求与响应

- TSF 将草稿 UTF-16 按每包 127 个码元写入 Main `AiTranslateRequest`；Server 后台
  `AiTranslate::RealtimeService` 执行 DPAPI 配置读取、Dota 2 术语匹配和 OpenAI 兼容请求。
- 结果经 Worker `AiTranslationResult` 分帧返回，布局在 `engine/contracts/ai_translate_pipe.h`。
- `AiTranslationDraft` 为新增可选能力位。v0.8 旧 DLL 不声明它，Server 仍保留旧能力，不会向
  不识别的新帧发送数据；新 DLL 遇旧 Server 时使用原输入路径。

## 5. 边界与验收

- 草稿最多 80 个 UTF-16 码元，覆盖游戏短句；超长、控制字符和密码/PIN 不进入草稿。
- 实时翻译关闭时不创建草稿，选词直接提交，行为与水杉原版一致。
- 必须实机验证：候选窗能显示汉字；选词回车后宿主只出现未提交草稿；下一颗回车出现多语言
  下拉；上下切换；确认回车后只提交一次译文；提交后的下一颗回车到达游戏聊天框。
- 自动化只能验证状态机、IPC 编译和草稿单元测试，不能替代 Dota 2 真机人工验收。
- v0.9.1 回归覆盖：候选态裸回车只在 AI 草稿开启、客户端协商且有候选时生效；`nihao` 高亮第二个
  候选中按回车，Server 回复 `CompositionRestored` 草稿承载该汉字，原始拼音缓冲清空。
