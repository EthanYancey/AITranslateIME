#pragma once

#include "ai_translate/language_catalog.h"
#include "ai_translate/term_catalog.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace AiTranslate
{
inline constexpr const char *kDefaultCloudProvider = "deepseek";
inline constexpr const char *kDefaultCloudEndpoint = "https://api.deepseek.com/chat/completions";
inline constexpr const char *kDefaultCloudModel = "deepseek-v4-flash";

struct CloudConfig
{
    bool enabled = false;
    std::string provider = kDefaultCloudProvider;
    std::string endpoint = kDefaultCloudEndpoint;
    std::string api_key;
    std::string model = kDefaultCloudModel;
    // auto | force | off. Auto omits response_format for loopback Ollama hosts
    // and sends json_object for OpenAI-compatible remote endpoints.
    std::string json_mode = "auto";
    std::vector<std::string> languages = DefaultLanguageList();
};

CloudConfig DefaultCloudConfig();

// Validates only the fields needed to issue a real request. Returns a user
// readable (non-secret) reason on failure.
bool ValidateCloudConfig(const CloudConfig &config, std::string &error);

// Endpoint safety: HTTPS for remote hosts; plain HTTP is restricted to
// loopback hosts (Ollama and local custom gateways). Userinfo, fragments and
// control/whitespace characters are rejected.
bool IsAllowedCloudEndpoint(std::string_view endpoint, std::string &error);
bool IsLoopbackCloudEndpoint(std::string_view endpoint);

// Builds an OpenAI-compatible Chat Completions JSON body. Only matched terms
// are included in the prompt; target languages are normalized and deduplicated.
// Returns an empty string and sets error when validation fails.
std::string BuildRealtimeTranslationRequestJson(const CloudConfig &config, std::string_view source,
                                                const std::vector<std::string> &target_languages,
                                                const std::vector<const IndustryTerm *> &matched_terms,
                                                std::string *error = nullptr);

struct ParsedTranslations
{
    bool ok = false;
    std::map<std::string, std::string> translations;
    std::string error;
};

// Extracts choices[0].message.content from a Chat Completions response, or a
// provider error.message when present.
bool ExtractAssistantContent(std::string_view response_json, std::string &content, std::string &error);

// Parses the assistant's JSON content (optionally fenced in Markdown) of the
// exact shape {"translations":{"en":"...","fr":"..."}}. Every requested
// language must be present and non-blank; partial batches fail atomically.
ParsedTranslations ParseRealtimeTranslationContent(std::string_view content,
                                                   const std::vector<std::string> &requested_languages);

ParsedTranslations ParseRealtimeTranslationResponse(std::string_view response_json,
                                                    const std::vector<std::string> &requested_languages);

std::string JsonEscape(std::string_view text);
} // namespace AiTranslate
