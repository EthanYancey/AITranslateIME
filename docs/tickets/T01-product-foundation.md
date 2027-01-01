# T01 产品基线与安装说明

状态：已完成（结构检查、文档检查、本机 Python 测试通过）。

## 范围

- 新建私有仓库 `EthanYancey/AITranslateIME-Windows`，基线上游 `develop` 保留完整提交历史与 GPL-3.0 文件。
- README 标注上游基座、上游 README 路径及 Valve 声明。
- 根 `AGENTS.md` 收紧为不超过 21 行；上游协作规则移到开发文档并保留可查。
- 安装文档明确 TSF DLL、程序本体和可修改数据目录的边界；安装向导文案与检查同步。

## 验收

- `node scripts/check-agent-docs.mjs` 通过，根规则逐行检查不超过 21 行。
- 结构检查通过，没有断链或未索引文档。
- README 两项声明逐字存在。

## 非范围

- 不改 COM CLSID/安装 AppId 的最终品牌隔离方案；该事项属于后续兼容性评审，避免在未验证双装的情况下贸然更换系统注册身份。
