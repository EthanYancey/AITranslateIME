#pragma once

#include "../../../engine/contracts/input_state_shortcuts.h"
#include "../IPC/HostSettingsChannel.h"

#include <Windows.h>
#include <string>
#include <vector>

namespace HostSettings
{
struct Hotkeys
{
    bool shift = true;
    bool ctrl = false;
    bool ctrl_alt_space = true;
    bool character_set_ctrl_shift_f = true;
    bool japanese_ctrl_shift_r = false;
    bool commit_pinyin_shift_enter = true;
    bool dr_dict_lookup_candidate = false;
    FanyImeInputStateShortcuts::Snapshot input_state;
    FanyImeHostSettings::Switches switches;
};

struct LanguageBarVisibility
{
    bool enabled = true;
    bool ime_mode = true;
    bool double_single_byte = true;
    bool punctuation = true;
};

struct AiTranslationSettings
{
    bool enabled = false;
    std::vector<std::string> languages = {"en", "fr", "ru", "de", "ja", "ko"};
};

void Bind(const HostSettingsChannel::Link *link);
bool Apply(HostSettingsChannel::Link &link);

bool ConfiguredDefaultImeModeIsChinese();
bool JapaneseInputMode();
void RefreshPunctuationLock();
LanguageBarVisibility LanguageBar();
Hotkeys SwitchLanguageHotkeys();
bool CandidateTranslationsEnabled();
bool VimModeEnabled();
// Non-secret [ai_translate] fields read by the injected TSF. The API key,
// endpoint and provider stay in Server so this DLL never handles credentials.
AiTranslationSettings AiTranslation();
} // namespace HostSettings
