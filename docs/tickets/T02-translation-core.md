# T02 实时翻译核心

状态：已完成（本机 C++17 核心与 Python 测试通过）。

## 范围

- `server/src/ai_translate/` 纯 C++17 核心：语言顺序清洗、状态机、按键决策、会话代次与原文摘要失效、目标语言切换。
- OpenAI 兼容请求体构造与响应解析（便携层），提示词注入命中的 Dota 2 行业术语。
- `resources/industry/game/dota2.tsv` 初始只读词表及解析器。
- 本机可执行测试覆盖 SPEC 中 A1–A8。

## 验收

- `bash scripts/test-aitranslate-portable.sh` 通过。
- `python3 -m unittest discover -s tests -p 'test_aitranslate.py'` 通过。
- 真实云端调用只作为可选人工测试，不在自动测试中消耗用户密钥。

## 后续

- 在 T03 中接入设置页持久化和凭证保护；在 T04 中接入 Server 实际请求线程与 TSF 选区。
