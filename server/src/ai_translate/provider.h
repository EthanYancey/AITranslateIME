#pragma once

#include "ai_translate/cloud_contract.h"
#include "ai_translate/translation_flow.h"

#include <string>
#include <vector>

namespace AiTranslate
{
enum class ProviderKind
{
    CloudOpenAiCompatible,
    LocalPostTrained,
};

enum class ProviderState
{
    Ready,
    Disabled,
    Misconfigured,
    NotInstalled,
};

struct TranslationRequest
{
    std::string source;
    std::vector<std::string> target_languages;
    SessionContext context;
    std::uint64_t generation = 0;
};

struct TranslationOutcome
{
    bool ok = false;
    ProviderState state = ProviderState::Disabled;
    std::map<std::string, std::string> translations;
    std::string error;
};

// Stable boundary for future providers. Network/window adapters implement this
// asynchronously around the pure request/response contract; local post-trained
// inference is deliberately only a disabled implementation in M1.
class TranslationProvider
{
  public:
    virtual ~TranslationProvider() = default;
    virtual ProviderKind Kind() const = 0;
    virtual ProviderState State() const = 0;
    virtual TranslationOutcome Translate(const TranslationRequest &request) const = 0;
};

class LocalPostTrainedProvider final : public TranslationProvider
{
  public:
    ProviderKind Kind() const override
    {
        return ProviderKind::LocalPostTrained;
    }
    ProviderState State() const override
    {
        return ProviderState::NotInstalled;
    }
    TranslationOutcome Translate(const TranslationRequest &) const override
    {
        TranslationOutcome outcome;
        outcome.state = ProviderState::NotInstalled;
        outcome.error = "本地后训练模型尚未安装；当前版本仅提供模块说明";
        return outcome;
    }
};
} // namespace AiTranslate
