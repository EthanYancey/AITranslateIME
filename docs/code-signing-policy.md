# Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

## Current status

AITranslateIME is a GPL-3.0 fork of [metasequoiaime/msime-windows](https://github.com/metasequoiaime/msime-windows).
The repository is public and the SignPath integration in `.github/workflows/release.yml` is prepared. The SignPath
Foundation application for this fork was submitted on 2027-01-01 and SignPath acknowledged receipt the same day;
review and onboarding are pending. A separate SignPath Foundation subscription must still be approved and configured
before the first SignPath-signed release. Releases up to and including v0.9.2 were
built with the repository's development-build self-signed certificate path; they are test builds, not SignPath
Foundation-signed production builds.

Once SignPath credentials are configured, production releases are signed only by the GitHub Actions workflow
on GitHub-hosted runners. No private signing key is stored in this repository or on a contributor machine.

## What gets signed

Only binaries built from this repository's own source code:

- the Server (`MetasequoiaImeServer.exe`) and helper executables shipped with it;
- the TSF text service DLLs (`MetasequoiaImeTsf.dll`, x64 and Win32);
- the installer `MetasequoiaIME_Setup_v<version>.exe`.

Third-party libraries built by vcpkg for the Server are shipped as their upstream builders produced them and are
never submitted to SignPath. The exact submitted file list is in
[`scripts/ci/signpath-files.ps1`](../scripts/ci/signpath-files.ps1); the SignPath artifact configurations are the
files under [`installer/signpath/`](../installer/signpath/).

## Source repository

- Repository: <https://github.com/EthanYancey/AITranslateIME-Windows>
- License: GPL-3.0 ([`LICENSE`](../LICENSE)); third-party notices are in
  [`THIRD_PARTY_NOTICES.txt`](../THIRD_PARTY_NOTICES.txt)
- Default and release branch: `main`
- Upstream base: <https://github.com/metasequoiaime/msime-windows> (GPL-3.0)

The AITranslateIME additions are original changes layered on the upstream input method: real-time translation
via the user's configured cloud endpoint, the AI translation settings page, and the Dota 2 industry glossary.
AITranslateIME uses the term “Code signing policy” on its home page and in release notes as required by SignPath
Foundation.

## Team roles

| Role | Member | Responsibility |
| --- | --- | --- |
| Author / committer / reviewer | [EthanYancey](https://github.com/EthanYancey) | Owns the repository, reviews changes and maintains release-critical files |
| Release manager / SignPath approver | [EthanYancey](https://github.com/EthanYancey) | Creates draft releases and approves release-signing requests in SignPath |
| Repository owner | [EthanYancey](https://github.com/EthanYancey), [GitHub profile](https://github.com/EthanYancey) | Owns the release-critical paths in [`.github/CODEOWNERS`](../.github/CODEOWNERS) |

AITranslateIME is currently a single-maintainer project. The repository owner is the only person authorized to
approve a SignPath signing request for the `release-signing` policy. All maintainers must use multi-factor
authentication for both GitHub and SignPath.

## Privacy policy

The privacy policy is [`PRIVACY.md`](../PRIVACY.md). In particular, AITranslateIME real-time translation is off
by default, only sends the selected source text to the OpenAI-compatible endpoint configured by the user after the
user explicitly opens the language picker, and includes no telemetry. Local post-trained translation is a disabled
placeholder and sends nothing.

## Test signing review

The Release workflow has a manual `test_signing` dispatch mode. It builds the selected commit on GitHub-hosted
runners, validates the SignPath `test-signing` policy and its pinned test certificate, submits the payload and
installer through the same artifact configurations as production, and stores the signed installer as a workflow
artifact only. It does not create or publish a GitHub Release. The test certificate is used only on the ephemeral
runner for verification and is never committed or published as a secret.

## Build and release process

1. Changes land on `main` after the repository's CI checks pass: Windows x64 and Win32 TSF builds, Server, Engine,
   UI framework, sanitizers, package contents, workflow validation and structural checks.
2. A release commit updates `version.txt` and the release notes. The repository owner creates a draft GitHub Release
   pinned to the full commit SHA.
3. The owner dispatches the Release workflow on `main` with the draft tag. Every job that leads to a signing request
   runs on GitHub-hosted runners; no signing job runs on a machine controlled by the maintainer.
4. The workflow verifies that the target commit is on `main`, builds every component from source, and submits two
   signing requests to SignPath: `payload` for the project binaries and `installer` for the Inno Setup installer.
   Each request requires the owner's approval in SignPath.
5. After SignPath returns the signed files, the workflow verifies every signature, compiles and submits the installer,
   attaches a build provenance attestation, and publishes the GitHub Release with the installer checksum.
6. Dictionaries and model inputs are downloaded from the releases pinned in `product-lock.json` and verified against
   their recorded hashes. They are not signed binaries.

Required repository configuration after SignPath approves the fork (see
[`docs/development/signpath-release.md`](development/signpath-release.md)):

- Variables: `WINDOWS_SIGNING_PROVIDER=signpath`, `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG`,
  `SIGNPATH_SIGNING_POLICY_SLUG`.
- Secret: `SIGNPATH_TOKEN`.

Until those credentials exist, the fork's public v0.9.2 release remains the self-signed development-build package and
is not represented as a SignPath Foundation-signed build.

## Reporting a problem

To report a signed binary that you believe was not built by this process, or another security/privacy issue, open a
private report at <https://github.com/EthanYancey/AITranslateIME-Windows/security/advisories/new>. You can also report a
suspected misuse of a SignPath Foundation certificate to <support@signpath.io> with a concise report and evidence.
