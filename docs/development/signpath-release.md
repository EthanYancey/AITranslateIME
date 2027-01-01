# SignPath 生产签名集成

AITranslateIME 的生产签名目标是 [SignPath Foundation](https://signpath.org/) 提供的免费开源代码签名。GitHub Actions 的签名请求代码已复用上游 `release.yml`，本页记录 fork 侧的配置、验证和发版流程。

当前状态：**仓库侧集成已完成，SignPath Foundation 申请表已于 2027-01-01 提交并收到 SignPath 收件确认；SignPath 表示将在接下来几个工作日内审核并联系。尚待审核通过、为本 fork 建立独立项目并签发 API token。** 在变量和 secret 配置前，正式 Release 不得标记为 SignPath 签名版；v0.9.2 仍是开发构建自签名包。

## 1. 申请前仓库条件

- 仓库公开、许可证为 GPL-3.0：<https://github.com/EthanYancey/AITranslateIME-Windows>。
- 首页与发布页使用 “Code signing policy” 标题，包含 SignPath 要求的标准声明。
- 代码签名政策：[docs/code-signing-policy.md](../code-signing-policy.md)。
- 隐私政策：[PRIVACY.md](../../PRIVACY.md)。
- 维护者/审批者：仓库所有者 [EthanYancey](https://github.com/EthanYancey)；发布前启用 GitHub 与 SignPath 的多因素认证。
- 上游基座 [metasequoiaime/msime-windows](https://github.com/metasequoiaime/msime-windows) 已采用 SignPath Foundation；本 fork 在 README、政策页和发布说明中明确标注来源与新增功能。
- 仅本项目自研/修改的二进制提交签名，第三方 vcpkg DLL 不提交：清单见 [`scripts/ci/signpath-files.ps1`](../../scripts/ci/signpath-files.ps1)。

## 2. SignPath 侧一次性设置

通过 <https://signpath.org/apply> 提交 SignPath.io 免费 OSS 订阅申请，填写：

- GitHub repository: `https://github.com/EthanYancey/AITranslateIME-Windows`
- Project name / slug: 建议 `AITranslateIME` / `aitranslateime`（以 SignPath 后台实际分配为准）
- License: GPL-3.0
- Code signing policy: `https://github.com/EthanYancey/AITranslateIME-Windows/blob/main/docs/code-signing-policy.md`
- Privacy policy: `https://github.com/EthanYancey/AITranslateIME-Windows/blob/main/PRIVACY.md`
- Approver: GitHub `@EthanYancey`
- 说明本仓库是 `metasequoiaime/msime-windows` 的 GPL-3.0 派生 fork，已发布并公开维护，新增 AITranslateIME 实时翻译、AI 翻译设置与 Dota 2 行业词表。

申请获批后，在 SignPath 项目后台完成：

1. 建立 project（slug 与 `SIGNPATH_PROJECT_SLUG` 一致）。
2. 添加两个 artifact configuration，内容分别取自：
   - [`installer/signpath/payload.xml`](../../installer/signpath/payload.xml) → slug `payload`
   - [`installer/signpath/installer.xml`](../../installer/signpath/installer.xml) → slug `installer`
3. 建立 signing policy：
   - `test-signing`，purpose `TestSigning`（用于 GitHub Actions 的 `test_signing=true` 预检，不发布 Release）
   - `release-signing`，purpose `ReleaseSigning`，审批人设为 `EthanYancey`
4. 为 CI 生成 API token，并确保 token 只存 GitHub Actions secret，不提交到仓库、不写入日志。

## 3. GitHub 仓库配置

在 SignPath 申请通过并取得 organization id、project slug、policy slug、API token 后，由仓库所有者执行一次（不要把 token 贴进 issue 或聊天记录）：

```bash
gh variable set WINDOWS_SIGNING_PROVIDER \
  -R EthanYancey/AITranslateIME-Windows --body signpath
gh variable set SIGNPATH_ORGANIZATION_ID \
  -R EthanYancey/AITranslateIME-Windows --body '<SignPath organization id>'
gh variable set SIGNPATH_PROJECT_SLUG \
  -R EthanYancey/AITranslateIME-Windows --body '<project slug>'
gh variable set SIGNPATH_SIGNING_POLICY_SLUG \
  -R EthanYancey/AITranslateIME-Windows --body release-signing
gh secret set SIGNPATH_TOKEN \
  -R EthanYancey/AITranslateIME-Windows --body '<SignPath API token>'
```

配置后可由仓库所有者核对名称（不要输出 secret 值）：

```bash
gh variable list -R EthanYancey/AITranslateIME-Windows
gh secret list -R EthanYancey/AITranslateIME-Windows
```

## 4. Test signing 预检（不发布）

在已配置 SignPath 凭据且 GitHub-hosted runner 可用的前提下，从 Mac 触发：

```bash
gh workflow run release.yml \
  -R EthanYancey/AITranslateIME-Windows --ref main -f test_signing=true
```

该路径会：

- 全部在 GitHub-hosted runner 上构建 TSF x64/Win32、Server，读取并固定 SignPath `test-signing` 证书；
- 提交 `payload` 与 `installer` 两个 SignPath 请求，等待测试策略审批；
- 将签名后的安装器上传为 workflow artifact，**不创建也不发布 GitHub Release**；
- 在 run summary 记录两条 SignPath 请求链接，供审批与复查；
- 校验返回文件的 SignerCertificate 与固定测试证书一致。

## 5. 正式 SignPath Release

1. 更新 `version.txt`、Windows 版本资源和发布说明，提交并推送到 `main`，确保 CI 通过。
2. 由仓库所有者创建指向该完整 commit SHA 的 draft Release，例如：
   ```bash
   gh release create v0.9.3 --draft --target <full-40-char-sha> \
     -R EthanYancey/AITranslateIME-Windows --title 'AITranslateIME v0.9.3'
   ```
3. 触发生产签名：
   ```bash
   gh workflow run release.yml \
     -R EthanYancey/AITranslateIME-Windows --ref main -f tag=v0.9.3
   ```
4. workflow 会验证 tag/版本/commit 在 `main` 上，提交 payload 和 installer 给 SignPath `release-signing` policy。仓库所有者需在 SignPath 中分别批准两次签名请求。
5. 签名返回后 workflow 会验证每个签名、生成 attestation，并把安装器、product manifest 与 SHA-256 发布到 GitHub Release。MSIME-Web/msime.app 通知步骤只对上游 `metasequoiaime/MSIME-Windows` 启用，本 fork 不触发。

## 6. 失败排查

- `WINDOWS_SIGNING_PROVIDER is signpath, but these are not configured`：GitHub Variables/Secret 未配齐，检查第 3 节四个变量与 `SIGNPATH_TOKEN`。
- SignPath 返回 unsigned / artifact configuration 错误：核对 SignPath 后台的 `payload.xml`、`installer.xml` 与仓库 `installer/signpath/` 内容一致，且新加的 `MetasequoiaIme*` 二进制已加入 `scripts/ci/signpath-files.ps1`。
- 签名者不匹配：`test_signing` 依赖 SignPath 测试证书校验；`release-signing` 必须使用 SignPath Foundation 正式证书，不能把测试签名包发布为生产版。
- 任何生产 release 仍应在发布后核对 GitHub Release 中安装器的 SHA-256 与 workflow attestation；本地自签名 v0.9.2 不视为 SignPath 签名证据。

