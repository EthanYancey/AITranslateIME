#include "ai_translate/translation_flow.h"

#include "ai_translate/language_catalog.h"

#include <algorithm>
#include <utility>

namespace AiTranslate
{
TranslationFlow::TranslationFlow() : TranslationFlow(DefaultLanguageList(), false)
{
}

TranslationFlow::TranslationFlow(std::vector<std::string> languages, bool enabled)
    : enabled_(enabled), languages_(NormalizeLanguageList(languages))
{
}

void TranslationFlow::SetEnabled(bool enabled)
{
    enabled_ = enabled;
    if (!enabled_)
        (void)Invalidate();
}

bool TranslationFlow::Enabled() const
{
    return enabled_;
}

void TranslationFlow::SetLanguages(const std::vector<std::string> languages)
{
    languages_ = NormalizeLanguageList(languages);
    if (highlighted_ >= languages_.size())
        highlighted_ = 0;
    // A changed language order in the middle of a selection must not let an old
    // response be applied to a target the user no longer sees as selected.
    if (IsActive())
        (void)Invalidate();
}

const std::vector<std::string> &TranslationFlow::Languages() const
{
    return languages_;
}

FlowState TranslationFlow::State() const
{
    return state_;
}

bool TranslationFlow::IsActive() const
{
    return state_ != FlowState::Idle;
}

std::uint64_t TranslationFlow::Generation() const
{
    return generation_;
}

std::optional<std::size_t> TranslationFlow::HighlightedIndex() const
{
    if (languages_.empty())
        return std::nullopt;
    return highlighted_;
}

std::optional<std::string> TranslationFlow::HighlightedLanguage() const
{
    if (languages_.empty())
        return std::nullopt;
    return languages_[highlighted_];
}

const std::string &TranslationFlow::Source() const
{
    return source_;
}

const SessionContext &TranslationFlow::Context() const
{
    return context_;
}

const std::string &TranslationFlow::LastError() const
{
    return last_error_;
}

void TranslationFlow::ResetActiveState()
{
    state_ = FlowState::Idle;
    context_ = {};
    source_.clear();
    highlighted_ = 0;
    request_in_flight_ = false;
    ready_translations_.clear();
    last_error_.clear();
}

FlowDecision TranslationFlow::AdvanceAndCancel(FlowAction action)
{
    const bool was_active = IsActive();
    ++generation_;
    ResetActiveState();
    FlowDecision decision;
    decision.action = was_active ? action : FlowAction::Consume;
    decision.generation = generation_;
    return decision;
}

FlowDecision TranslationFlow::OnCommit(const SessionContext &context, std::string source, bool sensitive)
{
    FlowDecision decision;
    decision.action = FlowAction::PassThrough;
    decision.generation = generation_;
    if (!enabled_ || sensitive || source.empty() || source.size() > kMaxRealtimeSourceBytes || context.client_id == 0 ||
        context.activation_epoch == 0)
    {
        if (IsActive())
        {
            ++generation_;
            ResetActiveState();
        }
        return decision;
    }

    ++generation_;
    ResetActiveState();
    state_ = FlowState::SourceSelected;
    context_ = context;
    source_ = std::move(source);
    decision.action = FlowAction::CaptureSelection;
    decision.generation = generation_;
    decision.target = languages_.front();
    decision.text = source_;
    return decision;
}

FlowDecision TranslationFlow::OnKey(FlowKey key, bool has_modifiers)
{
    FlowDecision decision;
    decision.generation = generation_;
    if (state_ == FlowState::Idle)
    {
        decision.action = FlowAction::PassThrough;
        return decision;
    }

    if (has_modifiers)
        return AdvanceAndCancel(FlowAction::CancelSelectionAndPassThrough);

    switch (state_)
    {
    case FlowState::Idle:
        decision.action = FlowAction::PassThrough;
        return decision;
    case FlowState::SourceSelected:
        if (key == FlowKey::Enter)
        {
            state_ = FlowState::PickerOpen;
            highlighted_ = 0;
            request_in_flight_ = true;
            ready_translations_.clear();
            last_error_.clear();
            decision.action = FlowAction::ShowPicker;
            decision.generation = generation_;
            decision.highlighted = highlighted_;
            decision.target = languages_.front();
            return decision;
        }
        if (key == FlowKey::Escape)
            return AdvanceAndCancel(FlowAction::CancelSelection);
        return AdvanceAndCancel(FlowAction::CancelSelectionAndPassThrough);

    case FlowState::PickerOpen:
        if (key == FlowKey::Up || key == FlowKey::Down)
        {
            const std::size_t count = languages_.size();
            highlighted_ = key == FlowKey::Up ? (highlighted_ + count - 1) % count : (highlighted_ + 1) % count;
            decision.action = FlowAction::MoveHighlight;
            decision.generation = generation_;
            decision.highlighted = highlighted_;
            decision.target = languages_[highlighted_];
            return decision;
        }
        if (key == FlowKey::Escape)
            return AdvanceAndCancel(FlowAction::CancelSelection);
        if (key != FlowKey::Enter)
            return AdvanceAndCancel(FlowAction::CancelSelectionAndPassThrough);
        {
            const std::string target = languages_[highlighted_];
            const auto ready = ready_translations_.find(target);
            if (ready != ready_translations_.end() && !ready->second.empty())
            {
                decision.action = FlowAction::ApplyTranslation;
                decision.generation = generation_;
                decision.target = target;
                decision.text = ready->second;
                ++generation_;
                ResetActiveState();
                return decision;
            }
            state_ = FlowState::Applying;
            decision.target = target;
            decision.generation = generation_;
            if (request_in_flight_)
            {
                decision.action = FlowAction::Consume;
                return decision;
            }
            // A previous batch failed: Enter retries using the same selection,
            // with the already-advanced generation as the new request token.
            last_error_.clear();
            request_in_flight_ = true;
            decision.action = FlowAction::RequestTranslation;
            return decision;
        }

    case FlowState::Applying:
        if (key == FlowKey::Escape)
            return AdvanceAndCancel(FlowAction::CancelSelection);
        if (key == FlowKey::Enter || key == FlowKey::Up || key == FlowKey::Down)
        {
            // Repeated confirm/navigation while the same request is pending
            // is consumed and never queues a second commit.
            decision.action = FlowAction::Consume;
            return decision;
        }
        return AdvanceAndCancel(FlowAction::CancelSelectionAndPassThrough);
    }
    decision.action = FlowAction::PassThrough;
    return decision;
}

FlowDecision TranslationFlow::ShowErrorFor(std::string message)
{
    FlowDecision decision;
    decision.action = FlowAction::ShowError;
    decision.generation = generation_;
    decision.highlighted = highlighted_;
    decision.target = languages_[highlighted_];
    decision.message = std::move(message);
    return decision;
}

FlowDecision TranslationFlow::OnTranslationsReady(std::uint64_t generation, const SessionContext &live_context,
                                                  std::string_view live_source, bool sensitive,
                                                  const std::map<std::string, std::string> &translations)
{
    FlowDecision decision;
    decision.generation = generation_;
    if (generation != generation_ || (state_ != FlowState::PickerOpen && state_ != FlowState::Applying))
    {
        decision.action = FlowAction::StaleDiscarded;
        return decision;
    }

    if (sensitive || live_context != context_ || live_source != source_)
    {
        ++generation_;
        ResetActiveState();
        decision.action = FlowAction::StaleDiscarded;
        decision.generation = generation_;
        decision.message = "focus or source text changed";
        return decision;
    }

    std::map<std::string, std::string> checked;
    for (const auto &language : languages_)
    {
        const auto found = translations.find(language);
        if (found == translations.end())
            return OnTranslationFailed(generation, "missing translation for " + language);
        const std::string value = TrimAscii(found->second);
        if (value.empty())
            return OnTranslationFailed(generation, "empty translation for " + language);
        checked.emplace(language, value);
    }

    ready_translations_ = std::move(checked);
    request_in_flight_ = false;
    last_error_.clear();
    if (state_ == FlowState::PickerOpen)
    {
        decision.action = FlowAction::TranslationsReady;
        decision.highlighted = highlighted_;
        decision.target = languages_[highlighted_];
        return decision;
    }

    const std::string target = languages_[highlighted_];
    const auto found = ready_translations_.find(target);
    if (found == ready_translations_.end() || found->second.empty())
        return OnTranslationFailed(generation, "missing selected translation");

    decision.action = FlowAction::ApplyTranslation;
    decision.generation = generation_;
    decision.highlighted = highlighted_;
    decision.target = target;
    decision.text = found->second;
    decision.message.clear();
    ++generation_;
    ResetActiveState();
    return decision;
}

FlowDecision TranslationFlow::OnTranslationFailed(std::uint64_t generation, std::string message)
{
    FlowDecision decision;
    decision.generation = generation_;
    if (generation != generation_ || (state_ != FlowState::PickerOpen && state_ != FlowState::Applying))
    {
        decision.action = FlowAction::StaleDiscarded;
        return decision;
    }
    request_in_flight_ = false;
    ready_translations_.clear();
    state_ = FlowState::PickerOpen;
    // Advance so a provider that calls both ready and failed callbacks for the
    // same request can never complete with the other response.
    ++generation_;
    last_error_ = message.empty() ? "translation failed" : std::move(message);
    return ShowErrorFor(last_error_);
}

FlowDecision TranslationFlow::Invalidate()
{
    if (!IsActive())
    {
        // Still advance: a response from a session already closed must stay stale.
        ++generation_;
        FlowDecision decision;
        decision.action = FlowAction::Consume;
        decision.generation = generation_;
        return decision;
    }
    return AdvanceAndCancel(FlowAction::CancelSelection);
}
} // namespace AiTranslate
