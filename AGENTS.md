# AITranslateIME

## Purpose
AITranslateIME is a Windows 10/11 text service and input method based on upstream msime-windows, adding an explicit-language real-time translation workflow on top of the preserved base input behavior.

## Verify
- `node scripts/check-agent-docs.mjs`
- `python3 -m unittest discover -s tests -p 'test_aitranslate.py'`
- `bash scripts/test-aitranslate-portable.sh`
- `bash scripts/check-structure.sh`

## Docs
- [Product specification](SPEC.md)
- [Tickets and delivery boundaries](docs/tickets/README.md)
- [Installation and data paths](docs/guide/installation.md)
- [Upstream collaboration rules (preserved)](docs/development/upstream-collaboration-rules.md)
- [Windows TSF rules](windows/AGENTS.md) · [Server rules](server/AGENTS.md) · [Engine rules](engine/AGENTS.md)
- [Contributing and build guide](CONTRIBUTING.md)
