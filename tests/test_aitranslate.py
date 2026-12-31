"""Portable acceptance checks for AITranslateIME's product baseline and core."""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import tomllib
import unittest


ROOT = Path(__file__).resolve().parents[1]
BUILD_SCRIPT = ROOT / "scripts" / "test-aitranslate-portable.sh"
BINARY = ROOT / "build" / "aitranslate" / "aitranslate_tests"


class ProductBaselineTests(unittest.TestCase):
    def test_readme_contains_required_attributions(self) -> None:
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn("本项目基座为上游的水杉输入法", readme)
        self.assertIn("[msime-windows](https://github.com/metasequoiaime/msime-windows)", readme)
        self.assertIn("README.upstream.md", readme)
        self.assertIn("Dota 2 及其英雄、物品名称归 Valve 所有，本项目与 Valve 无关。", readme)
        self.assertTrue((ROOT / "README.upstream.md").is_file())
        self.assertTrue((ROOT / "LICENSE").is_file())

    def test_root_agent_docs_contract(self) -> None:
        lines = (ROOT / "AGENTS.md").read_text(encoding="utf-8").rstrip("\n").splitlines()
        self.assertLessEqual(len(lines), 21)
        result = subprocess.run(
            ["node", "scripts/check-agent-docs.mjs"], cwd=ROOT, text=True, capture_output=True, check=False
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_check_agent_docs_rejects_overlong_file(self) -> None:
        node = shutil.which("node")
        if node is None:
            self.skipTest("node is unavailable")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "AGENTS.md").write_text("\n".join(f"line {i}" for i in range(22)) + "\n", encoding="utf-8")
            result = subprocess.run(
                [node, str(ROOT / "scripts" / "check-agent-docs.mjs"), str(root)],
                text=True,
                capture_output=True,
                check=False,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("maximum is 21", result.stderr)

    def test_install_docs_explain_tsf_and_data_path_split(self) -> None:
        text = (ROOT / "docs" / "guide" / "installation.md").read_text(encoding="utf-8")
        self.assertIn("AITranslateIME 的安装路径", text)
        self.assertIn("System32\\IME", text)
        self.assertIn("Program Files", text)
        self.assertIn("用户数据目录", text)
        self.assertIn("uiAccess", text)

    def test_ai_translate_config_templates_match_and_ship_disabled(self) -> None:
        paths = [
            ROOT / "installer" / "default_config" / "config.default.toml",
            ROOT / "server" / "assets" / "config" / "config.toml",
        ]
        parsed = [tomllib.loads(path.read_text(encoding="utf-8")) for path in paths]
        for config in parsed:
            section = config["ai_translate"]
            self.assertFalse(section["enabled"])
            self.assertEqual(section["provider"], "deepseek")
            self.assertEqual(section["endpoint"], "https://api.deepseek.com/chat/completions")
            self.assertEqual(section["model"], "deepseek-v4-flash")
            self.assertEqual(section["json_mode"], "auto")
            self.assertEqual(section["languages"], ["en", "fr", "ru", "de", "ja", "ko"])
            self.assertTrue(section["api_key"].startswith("<") and section["api_key"].endswith(">"))
        self.assertEqual(parsed[0]["ai_translate"], parsed[1]["ai_translate"])


class DotaTermCatalogTests(unittest.TestCase):
    def test_catalog_is_curated_and_structurally_valid(self) -> None:
        lines = (ROOT / "resources" / "industry" / "game" / "dota2.tsv").read_text(encoding="utf-8").splitlines()
        comments = "\n".join(line for line in lines if line.startswith("#"))
        self.assertIn("Valve", comments)
        self.assertIn("not affiliated with Valve", comments)
        rows = [line.split("\t") for line in lines if line and not line.startswith("#")]
        self.assertEqual(rows[0], ["category", "code", "english", "zh", "ru", "aliases"])
        data = rows[1:]
        self.assertGreaterEqual(len(data), 80)
        codes: set[str] = set()
        for index, row in enumerate(data, start=2):
            self.assertEqual(len(row), 6, f"line {index}")
            category, code, english, chinese, _russian, _aliases = row
            self.assertIn(category, {"mechanic", "role", "item", "hero", "chat"})
            self.assertRegex(code, r"^[a-z0-9]+(?:-[a-z0-9]+)*$")
            self.assertNotIn(code, codes)
            codes.add(code)
            self.assertTrue(english.strip() and chinese.strip(), f"line {index}")
        for required in ("bkb", "aegis", "roshan", "mid", "carry"):
            self.assertIn(required, codes)


class PortableCoreTests(unittest.TestCase):
    def test_a_portable_cpp_suite(self) -> None:
        cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++") or shutil.which("g++")
        if cxx is None:
            self.skipTest("no C++17 compiler")
        result = subprocess.run(["bash", str(BUILD_SCRIPT)], cwd=ROOT, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertIn("aitranslate portable tests: PASS", result.stdout)

    def test_b_built_chat_request_is_valid_json_and_grounded_in_matched_terms(self) -> None:
        if not BINARY.exists():
            self.skipTest("run test_portable_cpp_suite first to build the probe")
        source = 'Buy "BKB" before Roshan\nand group up'
        result = subprocess.run(
            [str(BINARY), "--print-request", source], cwd=ROOT, text=True, capture_output=True, check=False
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        body = json.loads(result.stdout)
        self.assertEqual(body["model"], "deepseek-v4-flash")
        self.assertFalse(body["stream"])
        self.assertEqual(body["response_format"], {"type": "json_object"})
        self.assertEqual([message["role"] for message in body["messages"]], ["system", "user"])
        self.assertIn("Black King Bar => 黑皇杖", body["messages"][0]["content"])
        self.assertIn("Roshan => 肉山", body["messages"][0]["content"])
        self.assertNotIn("Lion => 莱恩", body["messages"][0]["content"])
        user = json.loads(body["messages"][1]["content"])
        self.assertEqual(user, {"source": source, "target_languages": ["en", "fr"]})


if __name__ == "__main__":
    unittest.main()
