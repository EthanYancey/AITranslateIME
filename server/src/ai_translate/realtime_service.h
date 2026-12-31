#pragma once

#include <cstdint>
#include <string>

namespace AiTranslate
{
// Single background worker for explicit-language realtime translation. The
// Main-pipe reader only enqueues a completed source snapshot; cloud I/O never
// runs on key handling, UI or pipe-listener threads.
namespace RealtimeService
{
void Start();
void Stop();
bool Submit(std::uint64_t client_id, std::uint64_t activation_epoch, std::uint64_t request_id,
            std::wstring source_utf16);
} // namespace RealtimeService
} // namespace AiTranslate
