#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$repo_root/build/aitranslate"
mkdir -p "$build_dir"

cxx="${CXX:-c++}"
"$cxx" -std=c++17 -Wall -Wextra -Wpedantic -Werror \
  -I"$repo_root/server/src" \
  -DAITRANSLATE_REPO_ROOT="\"$repo_root\"" \
  "$repo_root/server/src/ai_translate/language_catalog.cpp" \
  "$repo_root/server/src/ai_translate/term_catalog.cpp" \
  "$repo_root/server/src/ai_translate/translation_flow.cpp" \
  "$repo_root/server/src/ai_translate/cloud_contract.cpp" \
  "$repo_root/server/src/ai_translate/draft_session.cpp" \
  "$repo_root/server/tests/aitranslate/test_ai_translate_portable.cpp" \
  -o "$build_dir/aitranslate_tests"

"$build_dir/aitranslate_tests" "$@"
