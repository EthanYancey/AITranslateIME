#include "ai_translate/term_catalog.h"

#include "ai_translate/language_catalog.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace AiTranslate
{
namespace
{
std::vector<std::string> Split(std::string_view text, char delimiter)
{
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t end = text.find(delimiter, start);
        const std::size_t count = end == std::string_view::npos ? text.size() - start : end - start;
        fields.push_back(TrimAscii(text.substr(start, count)));
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return fields;
}

bool IsAsciiCode(std::string_view code)
{
    if (code.empty())
        return false;
    for (const unsigned char ch : code)
    {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-'))
            return false;
    }
    return code.front() != '-' && code.back() != '-';
}

bool IsAsciiWordChar(unsigned char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
}

bool IsAsciiWord(std::string_view text)
{
    if (text.empty())
        return false;
    for (const unsigned char ch : text)
    {
        if (!IsAsciiWordChar(ch) && ch != ' ' && ch != '-' && ch != '\'')
            return false;
    }
    return true;
}

bool ContainsPhrase(std::string_view lowered_text, std::string_view raw_needle)
{
    const std::string needle = LowerAscii(TrimAscii(raw_needle));
    if (needle.empty() || needle.size() > lowered_text.size())
        return false;
    const bool word_like = IsAsciiWord(needle);
    std::size_t pos = lowered_text.find(needle);
    while (pos != std::string_view::npos)
    {
        const bool left_ok =
            !word_like || pos == 0 || !IsAsciiWordChar(static_cast<unsigned char>(lowered_text[pos - 1]));
        const std::size_t after = pos + needle.size();
        const bool right_ok = !word_like || after == lowered_text.size() ||
                              !IsAsciiWordChar(static_cast<unsigned char>(lowered_text[after]));
        if (left_ok && right_ok)
            return true;
        pos = lowered_text.find(needle, pos + 1);
    }
    return false;
}

bool TermMatches(const IndustryTerm &term, std::string_view lowered_text)
{
    if (ContainsPhrase(lowered_text, term.english) || ContainsPhrase(lowered_text, term.code) ||
        ContainsPhrase(lowered_text, term.chinese) || ContainsPhrase(lowered_text, term.russian))
        return true;
    return std::any_of(term.aliases.begin(), term.aliases.end(),
                       [lowered_text](const std::string &alias) { return ContainsPhrase(lowered_text, alias); });
}
} // namespace

bool IsValidIndustryCategory(std::string_view category)
{
    return category == "mechanic" || category == "role" || category == "item" || category == "hero" ||
           category == "chat";
}

bool ParseTermCatalog(std::string_view tsv, TermCatalog &catalog, std::string &error)
{
    catalog.terms.clear();
    error.clear();
    std::unordered_set<std::string> codes;
    std::size_t line_number = 0;
    std::size_t start = 0;
    while (start <= tsv.size())
    {
        const std::size_t end = tsv.find('\n', start);
        std::string_view line = end == std::string_view::npos ? tsv.substr(start) : tsv.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        ++line_number;
        const std::string trimmed = TrimAscii(line);
        if (!trimmed.empty() && trimmed.front() != '#')
        {
            if (trimmed.rfind("category\t", 0) == 0)
            {
                // Header row is accepted once; any repeated header is rejected as a bad data row.
                if (!catalog.terms.empty())
                {
                    error = "unexpected header at line " + std::to_string(line_number);
                    catalog.terms.clear();
                    return false;
                }
            }
            else
            {
                const std::vector<std::string> fields = Split(line, '\t');
                if (fields.size() != 6)
                {
                    error = "line " + std::to_string(line_number) + " must have 6 tab-separated columns";
                    catalog.terms.clear();
                    return false;
                }
                IndustryTerm term;
                term.category = fields[0];
                term.code = fields[1];
                term.english = fields[2];
                term.chinese = fields[3];
                term.russian = fields[4];
                if (!IsValidIndustryCategory(term.category))
                {
                    error = "line " + std::to_string(line_number) + " has unknown category";
                    catalog.terms.clear();
                    return false;
                }
                if (!IsAsciiCode(term.code))
                {
                    error = "line " + std::to_string(line_number) + " has invalid term code";
                    catalog.terms.clear();
                    return false;
                }
                if (term.english.empty() || term.chinese.empty())
                {
                    error = "line " + std::to_string(line_number) + " is missing English or Chinese text";
                    catalog.terms.clear();
                    return false;
                }
                if (!codes.insert(term.code).second)
                {
                    error = "line " + std::to_string(line_number) + " repeats term code " + term.code;
                    catalog.terms.clear();
                    return false;
                }
                if (!fields[5].empty())
                {
                    for (std::string alias : Split(fields[5], ';'))
                    {
                        alias = TrimAscii(alias);
                        if (!alias.empty() &&
                            std::find(term.aliases.begin(), term.aliases.end(), alias) == term.aliases.end())
                            term.aliases.push_back(std::move(alias));
                    }
                }
                catalog.terms.push_back(std::move(term));
            }
        }
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    if (catalog.terms.empty())
    {
        error = "term catalog has no data rows";
        return false;
    }
    return true;
}

std::vector<const IndustryTerm *> MatchIndustryTerms(const TermCatalog &catalog, std::string_view text)
{
    const std::string lowered_text = LowerAscii(text);
    std::vector<const IndustryTerm *> matches;
    for (const auto &term : catalog.terms)
    {
        if (TermMatches(term, lowered_text))
            matches.push_back(&term);
    }
    return matches;
}
} // namespace AiTranslate
