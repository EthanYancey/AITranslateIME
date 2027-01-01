#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace AiTranslate
{
// Server-owned source draft for the realtime workflow. Candidate returns are
// staged here instead of reaching the host document. Only the confirmed
// translation is committed by TSF.
class DraftSession
{
  public:
    static constexpr std::size_t kMaxDraftUnits = 80;

    void Activate(std::uint64_t client_id, std::uint64_t activation_epoch);
    bool Append(std::uint64_t client_id, std::uint64_t activation_epoch, const std::wstring &part);
    bool Replace(std::uint64_t client_id, std::uint64_t activation_epoch, const std::wstring &text);
    void ClearFor(std::uint64_t client_id, std::uint64_t activation_epoch);
    void ClearAll();
    std::wstring Text() const;

  private:
    struct Origin
    {
        std::uint64_t client_id = 0;
        std::uint64_t activation_epoch = 0;
        bool operator==(const Origin &other) const
        {
            return client_id == other.client_id && activation_epoch == other.activation_epoch;
        }
    };
    mutable std::mutex mutex_;
    Origin origin_{};
    std::wstring text_;
};

DraftSession &AiTranslateDraft();
} // namespace AiTranslate
