#include "ai_translate/realtime_service.h"

#include "ai/chat_completions.h"
#include "ai_translate/cloud_contract.h"
#include "config/ime_config.h"
#include "ipc/ipc.h"
#include "utils/common_utils.h"
#include "engine/contracts/ai_translate_pipe.h"
#include "engine/contracts/windows_ipc.h"

#include <Windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AiTranslate::RealtimeService
{
namespace
{
using FanyImeAiTranslate::WireString;

constexpr long kRealtimeTranslationTimeoutMs = 30000;

struct Job
{
    std::uint64_t client_id = 0;
    std::uint64_t activation_epoch = 0;
    std::uint64_t request_id = 0;
    std::wstring source_utf16;
};

struct SharedState
{
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Job> jobs;
    std::thread worker;
    bool started = false;
    std::atomic_bool stopping{false};
};

SharedState &State()
{
    static SharedState state;
    return state;
}

bool Utf8ToWide(const std::string &text, std::wstring &out)
{
    out.clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return false;
    const int required =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (required <= 0)
        return false;
    out.resize(static_cast<std::size_t>(required));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(),
                               required) == required;
}

bool WideToUtf8(const std::wstring &text, std::string &out)
{
    out.clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return false;
    const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (required <= 0)
        return false;
    out.resize(static_cast<std::size_t>(required));
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(),
                               required, nullptr, nullptr) == required;
}

CloudConfig ConfiguredCloud()
{
    const AiTranslateConfig configured = GetConfiguredAiTranslate();
    CloudConfig cloud;
    cloud.enabled = configured.enabled;
    cloud.provider = configured.provider;
    cloud.endpoint = configured.endpoint;
    cloud.api_key = configured.api_key;
    cloud.model = configured.model;
    cloud.json_mode = configured.json_mode;
    cloud.languages = NormalizeLanguageList(configured.languages);
    return cloud;
}

TermCatalog LoadDotaCatalog()
{
    TermCatalog catalog;
    try
    {
        std::filesystem::path path =
            std::filesystem::path(CommonUtils::get_ime_data_path_w()) / L"industry" / L"game" / L"dota2.tsv";
        std::ifstream input(path, std::ios::binary);
        if (!input)
            return catalog;
        const std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        std::string error;
        TermCatalog parsed;
        if (ParseTermCatalog(bytes, parsed, error))
            catalog = std::move(parsed);
    }
    catch (...)
    {
        // Missing/invalid optional glossary data never blocks basic translation.
    }
    return catalog;
}

void SendPayload(const Job &job, const WireString &payload)
{
    auto frames = FanyImeAiTranslate::EncodeWorkerFrames(job.request_id, payload);
    if (frames.empty())
    {
        frames = FanyImeAiTranslate::EncodeWorkerFrames(
            job.request_id, FanyImeAiTranslate::EncodeErrorPayload(WireString(L"译文结果过长")));
    }
    if (frames.empty())
        return;
    std::vector<FanyImeNamedpipeDataToTsfWorkerThread> packets;
    packets.reserve(frames.size());
    for (const auto &frame : frames)
    {
        FanyImeNamedpipeDataToTsfWorkerThread packet = {};
        packet.msg_type = FanyImeWorkerReplyType::AiTranslationResult;
        if (frame.size() > std::size(packet.data))
            return;
        std::copy(frame.begin(), frame.end(), packet.data);
        packets.push_back(packet);
    }
    SendAiTranslationResultToTsfWorker(job.client_id, job.activation_epoch, std::move(packets));
}

void Process(const Job &job)
{
    SharedState &state = State();
    const auto fail = [&job](const std::string &reason) {
        std::wstring wide;
        Utf8ToWide(reason.empty() ? "translation failed" : reason, wide);
        SendPayload(job, FanyImeAiTranslate::EncodeErrorPayload(wide));
    };

    CloudConfig config = ConfiguredCloud();
    std::string error;
    if (!ValidateCloudConfig(config, error))
    {
        fail(error);
        return;
    }
    std::string source_utf8;
    if (!WideToUtf8(job.source_utf16, source_utf8) || source_utf8.empty() ||
        source_utf8.size() > FanyImeAiTranslate::kMaxSourceUtf8Bytes)
    {
        fail("原文为空或超过长度限制");
        return;
    }
    const TermCatalog catalog = LoadDotaCatalog();
    const auto matched_terms = MatchIndustryTerms(catalog, source_utf8);
    std::string request_body =
        BuildRealtimeTranslationRequestJson(config, source_utf8, config.languages, matched_terms, &error);
    if (request_body.empty())
    {
        fail(error);
        return;
    }

    const ChatCompletions::Result result =
        ChatCompletions::FetchContent(config.endpoint, config.api_key, request_body, kRealtimeTranslationTimeoutMs,
                                      [&state] { return state.stopping.load(std::memory_order_relaxed); });
    if (state.stopping.load(std::memory_order_relaxed))
        return;
    if (!result.content)
    {
        fail(ChatCompletions::DescribeFailure(result.failure, result.detail));
        return;
    }
    const ParsedTranslations parsed = ParseRealtimeTranslationContent(*result.content, config.languages);
    if (!parsed.ok)
    {
        fail(parsed.error);
        return;
    }
    std::vector<std::pair<std::string, WireString>> translated;
    translated.reserve(parsed.translations.size());
    for (const auto &entry : parsed.translations)
    {
        WireString wide;
        if (!Utf8ToWide(entry.second, wide) || wide.empty())
        {
            fail("翻译服务返回了无效译文");
            return;
        }
        translated.emplace_back(entry.first, std::move(wide));
    }
    WireString payload;
    if (!FanyImeAiTranslate::EncodeSuccessPayload(translated, payload))
    {
        fail("译文结果过长，请缩短原文后重试");
        return;
    }
    SendPayload(job, payload);
}

void WorkerLoop()
{
    SharedState &state = State();
    for (;;)
    {
        Job job;
        {
            std::unique_lock lock(state.mutex);
            state.ready.wait(
                lock, [&state] { return state.stopping.load(std::memory_order_acquire) || !state.jobs.empty(); });
            if (state.stopping.load(std::memory_order_acquire) && state.jobs.empty())
                return;
            job = std::move(state.jobs.front());
            state.jobs.pop_front();
        }
        Process(job);
    }
}
} // namespace

void Start()
{
    SharedState &state = State();
    std::lock_guard lock(state.mutex);
    if (state.started)
        return;
    state.stopping.store(false, std::memory_order_release);
    state.jobs.clear();
    state.worker = std::thread(WorkerLoop);
    state.started = true;
}

void Stop()
{
    SharedState &state = State();
    {
        std::lock_guard lock(state.mutex);
        if (!state.started)
            return;
        state.stopping.store(true, std::memory_order_release);
        state.jobs.clear();
    }
    state.ready.notify_all();
    if (state.worker.joinable())
        state.worker.join();
    std::lock_guard lock(state.mutex);
    state.started = false;
}

bool Submit(std::uint64_t client_id, std::uint64_t activation_epoch, std::uint64_t request_id,
            std::wstring source_utf16)
{
    SharedState &state = State();
    if (client_id == 0 || activation_epoch == 0 || request_id == 0 || request_id == UINT64_MAX ||
        source_utf16.empty() || state.stopping.load(std::memory_order_acquire))
        return false;
    {
        std::lock_guard lock(state.mutex);
        if (!state.started || state.stopping.load(std::memory_order_acquire) || state.jobs.size() >= 16)
            return false;
        state.jobs.push_back(Job{client_id, activation_epoch, request_id, std::move(source_utf16)});
    }
    state.ready.notify_one();
    return true;
}
} // namespace AiTranslate::RealtimeService
