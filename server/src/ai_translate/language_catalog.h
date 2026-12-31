#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace AiTranslate
{
struct LanguageInfo
{
    const char *code;
    const char *chinese_name;
    const char *english_name;
};

// Product default order from SPEC.md. Keep this list short and ordered: the
// picker highlights index 0, which is English unless the user changes it.
inline constexpr std::string_view kDefaultLanguageCodes[] = {"en", "fr", "ru", "de", "ja", "ko"};

// Codes accepted in settings. The picker accepts any subset in user order.
const std::vector<LanguageInfo> &SupportedLanguages();

// Trims, lower-cases ASCII, resolves common names/aliases, removes unknown and
// duplicate codes, and preserves the user's first-occurrence order. An empty or
// entirely invalid list falls back to {"en"} so a picker is never empty.
std::vector<std::string> NormalizeLanguageList(const std::vector<std::string> &requested);

// Default six-language order from kDefaultLanguageCodes.
std::vector<std::string> DefaultLanguageList();

const LanguageInfo *FindLanguage(std::string_view code);

std::string TrimAscii(std::string_view value);
std::string LowerAscii(std::string_view value);
} // namespace AiTranslate
