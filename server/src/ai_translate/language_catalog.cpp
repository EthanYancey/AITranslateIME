#include "ai_translate/language_catalog.h"

#include <algorithm>
#include <cctype>

namespace AiTranslate
{
namespace
{
const std::vector<LanguageInfo> kSupported = {
    {"en", "英语", "English"},        {"zh", "简体中文", "Chinese"}, {"fr", "法语", "French"},
    {"ru", "俄语", "Russian"},        {"de", "德语", "German"},      {"ja", "日语", "Japanese"},
    {"ko", "韩语", "Korean"},         {"es", "西班牙语", "Spanish"}, {"it", "意大利语", "Italian"},
    {"pt", "葡萄牙语", "Portuguese"}, {"th", "泰语", "Thai"},        {"vi", "越南语", "Vietnamese"},
};

std::string ResolveAlias(std::string code)
{
    if (code == "zh-cn" || code == "zh-hans" || code == "zh_cn" || code == "zh_hans" || code == "chinese" ||
        code == "mandarin")
        return "zh";
    if (code == "english")
        return "en";
    if (code == "french" || code == "francais" || code == "français")
        return "fr";
    if (code == "russian")
        return "ru";
    if (code == "german" || code == "deutsch")
        return "de";
    if (code == "japanese")
        return "ja";
    if (code == "korean")
        return "ko";
    if (code == "spanish" || code == "espanol" || code == "español")
        return "es";
    if (code == "italian")
        return "it";
    if (code == "portuguese")
        return "pt";
    if (code == "thai")
        return "th";
    if (code == "vietnamese")
        return "vi";
    return code;
}
} // namespace

std::string TrimAscii(std::string_view value)
{
    std::size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])) != 0)
        ++begin;
    std::size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0)
        --end;
    return std::string(value.substr(begin, end - begin));
}

std::string LowerAscii(std::string_view value)
{
    std::string lowered(value);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char ch) {
        return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : static_cast<char>(ch);
    });
    return lowered;
}

const std::vector<LanguageInfo> &SupportedLanguages()
{
    return kSupported;
}

const LanguageInfo *FindLanguage(std::string_view code)
{
    const auto normalized = LowerAscii(TrimAscii(code));
    for (const auto &language : kSupported)
    {
        if (normalized == language.code)
            return &language;
    }
    return nullptr;
}

std::vector<std::string> NormalizeLanguageList(const std::vector<std::string> &requested)
{
    std::vector<std::string> normalized;
    normalized.reserve(std::min(requested.size(), kSupported.size()));
    for (const auto &raw : requested)
    {
        std::string code = ResolveAlias(LowerAscii(TrimAscii(raw)));
        if (FindLanguage(code) == nullptr)
            continue;
        if (std::find(normalized.begin(), normalized.end(), code) == normalized.end())
            normalized.push_back(std::move(code));
    }
    if (normalized.empty())
        normalized.emplace_back("en");
    return normalized;
}

std::vector<std::string> DefaultLanguageList()
{
    std::vector<std::string> languages;
    for (const auto code : kDefaultLanguageCodes)
        languages.emplace_back(code);
    return languages;
}
} // namespace AiTranslate
