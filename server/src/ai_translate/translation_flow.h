#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace AiTranslate
{
inline constexpr std::size_t kMaxRealtimeSourceBytes = 8192;

// Identity of one TSF selection. client_id is PID<<32|TID in production; the
// remaining fields are monotonic fences issued by TSF/Server focus handling.
struct SessionContext
{
    std::uint64_t client_id = 0;
    std::uint64_t activation_epoch = 0;
    std::uint64_t focus_token = 0;
    std::uint64_t composition_epoch = 0;

    bool operator==(const SessionContext &other) const
    {
        return client_id == other.client_id && activation_epoch == other.activation_epoch &&
               focus_token == other.focus_token && composition_epoch == other.composition_epoch;
    }
    bool operator!=(const SessionContext &other) const
    {
        return !(*this == other);
    }
};

enum class FlowState
{
    Idle,
    SourceSelected,
    PickerOpen,
    Applying,
};

enum class FlowKey
{
    Enter,
    Up,
    Down,
    Escape,
    Other,
};

enum class FlowAction
{
    PassThrough,
    Consume,
    CaptureSelection,
    ShowPicker,
    MoveHighlight,
    TranslationsReady,
    ApplyTranslation,
    RequestTranslation,
    ShowError,
    CancelSelection,
    CancelSelectionAndPassThrough,
    StaleDiscarded,
};

struct FlowDecision
{
    FlowAction action = FlowAction::PassThrough;
    std::optional<std::uint64_t> generation;
    std::optional<std::size_t> highlighted;
    std::optional<std::string> target;
    std::string text;
    std::string message;
};

// Pure, host-independent state machine for the explicit-language translation
// flow. It owns no network, TSF or window state. Callers apply a decision and
// perform the requested translation; a result is only accepted when its
// generation and live focus/source snapshot still match this session.
class TranslationFlow
{
  public:
    TranslationFlow();
    TranslationFlow(std::vector<std::string> languages, bool enabled);

    void SetEnabled(bool enabled);
    bool Enabled() const;
    void SetLanguages(const std::vector<std::string> languages);
    const std::vector<std::string> &Languages() const;

    FlowState State() const;
    bool IsActive() const;
    std::uint64_t Generation() const;
    std::optional<std::size_t> HighlightedIndex() const;
    std::optional<std::string> HighlightedLanguage() const;
    const std::string &Source() const;
    const SessionContext &Context() const;
    const std::string &LastError() const;

    // Called only after a normal candidate/text commit. It is never called for
    // an Enter that is still composing candidates.
    FlowDecision OnCommit(const SessionContext &context, std::string source, bool sensitive = false);

    // Bare-key input in the current flow state. has_modifiers covers Shift,
    // Ctrl, Alt and Win: chords always invalidate the active selection and pass
    // through to the host.
    FlowDecision OnKey(FlowKey key, bool has_modifiers = false);

    // The whole requested language batch returned. A missing/blank language is
    // a failure, never a partial replacement. live_context/live_source are read
    // from the edit session immediately before a write is allowed.
    FlowDecision OnTranslationsReady(std::uint64_t generation, const SessionContext &live_context,
                                     std::string_view live_source, bool sensitive,
                                     const std::map<std::string, std::string> &translations);

    FlowDecision OnTranslationFailed(std::uint64_t generation, std::string message);

    // Focus loss, field switch, host composition termination, pointer movement
    // or any other external invalidation. Always advances the generation so a
    // late response for the previous selection cannot be applied.
    FlowDecision Invalidate();

  private:
    FlowDecision AdvanceAndCancel(FlowAction action = FlowAction::CancelSelection);
    FlowDecision ShowErrorFor(std::string message);
    void ResetActiveState();

    bool enabled_ = false;
    std::vector<std::string> languages_;
    FlowState state_ = FlowState::Idle;
    std::uint64_t generation_ = 0;
    SessionContext context_{};
    std::string source_;
    std::size_t highlighted_ = 0;
    bool request_in_flight_ = false;
    std::map<std::string, std::string> ready_translations_;
    std::string last_error_;
};
} // namespace AiTranslate
