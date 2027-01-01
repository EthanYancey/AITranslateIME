#include "ai_translate/draft_session.h"

#include <mutex>

namespace AiTranslate
{
void DraftSession::Activate(std::uint64_t client_id, std::uint64_t activation_epoch)
{
    const Origin next{client_id, activation_epoch};
    std::lock_guard lock(mutex_);
    if (!(next == origin_))
    {
        origin_ = next;
        text_.clear();
    }
}

bool DraftSession::Append(std::uint64_t client_id, std::uint64_t activation_epoch, const std::wstring &part)
{
    const Origin next{client_id, activation_epoch};
    std::lock_guard lock(mutex_);
    if (!(next == origin_))
    {
        origin_ = next;
        text_.clear();
    }
    if (part.empty() || text_.size() + part.size() > kMaxDraftUnits)
        return false;
    for (const wchar_t ch : part)
        if (ch < 0x20 || ch == 0x7F || ch == 0x2028 || ch == 0x2029)
            return false;
    text_ += part;
    return true;
}

bool DraftSession::Replace(std::uint64_t client_id, std::uint64_t activation_epoch, const std::wstring &text)
{
    const Origin next{client_id, activation_epoch};
    std::lock_guard lock(mutex_);
    if (!(next == origin_) || text.empty() || text.size() > kMaxDraftUnits)
        return false;
    for (const wchar_t ch : text)
        if (ch < 0x20 || ch == 0x7F || ch == 0x2028 || ch == 0x2029)
            return false;
    text_ = text;
    return true;
}

void DraftSession::ClearFor(std::uint64_t client_id, std::uint64_t activation_epoch)
{
    const Origin next{client_id, activation_epoch};
    std::lock_guard lock(mutex_);
    if (next == origin_)
        text_.clear();
}

void DraftSession::ClearAll()
{
    std::lock_guard lock(mutex_);
    origin_ = {};
    text_.clear();
}

std::wstring DraftSession::Text() const
{
    std::lock_guard lock(mutex_);
    return text_;
}

DraftSession &AiTranslateDraft()
{
    static DraftSession draft;
    return draft;
}
} // namespace AiTranslate
