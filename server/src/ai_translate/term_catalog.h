#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace AiTranslate
{
struct IndustryTerm
{
    std::string category;
    std::string code;
    std::string english;
    std::string chinese;
    std::string russian;
    std::vector<std::string> aliases;
};

struct TermCatalog
{
    std::vector<IndustryTerm> terms;
};

// Parses the six-column TSV shipped at resources/industry/game/dota2.tsv:
// category, code, english, zh, ru, aliases (semicolon-separated). Blank and
// comment lines are ignored. A single malformed data row rejects the whole
// catalog so runtime prompt injection never sees a half-valid glossary.
bool ParseTermCatalog(std::string_view tsv, TermCatalog &catalog, std::string &error);

// Returns matching entries in catalog order. ASCII words and aliases match on
// token boundaries and case-insensitively; CJK/Cyrillic phrases match as
// substrings. Matching is only for prompt grounding and picker search; it does
// not change upstream candidate priority.
std::vector<const IndustryTerm *> MatchIndustryTerms(const TermCatalog &catalog, std::string_view text);

bool IsValidIndustryCategory(std::string_view category);
} // namespace AiTranslate
