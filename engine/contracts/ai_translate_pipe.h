#pragma once

// Framed realtime-translation results on the existing Server -> TSF worker
// pipe. The request travels on Main in fixed FanyImeNamedpipeData packets;
// this header owns the response framing and its bounded UTF-16 payload.
#include "ipc_protocol_limits.h"
#include "windows_ipc.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace FanyImeAiTranslate
{
using WireString = std::basic_string<FanyImeWireChar>;

inline constexpr std::size_t kPacketChars = FanyImePipeLimits::CandidateTextCapacity;
inline constexpr std::size_t kHeaderChars = 33;
inline constexpr std::size_t kMaxChunkChars = kPacketChars - kHeaderChars - 1;
// 8192 ASCII UTF-8 bytes fit in 65 packets of 127 UTF-16 code units.
inline constexpr std::size_t kMaxRequestChunks = 65;
inline constexpr std::size_t kMaxPayloadChars = 8000;
inline constexpr std::uint32_t kMaxFrames = 64;
inline constexpr std::size_t kMaxSourceUtf8Bytes = 8192;

inline WireString WidenAscii(const char *text)
{
    WireString out;
    if (!text)
        return out;
    while (*text)
        out.push_back(static_cast<FanyImeWireChar>(static_cast<unsigned char>(*text++)));
    return out;
}

inline char NarrowAscii(FanyImeWireChar ch)
{
    return ch >= 0x20 && ch <= 0x7e ? static_cast<char>(ch) : '\0';
}

struct WorkerFrame
{
    bool valid = false;
    std::uint64_t request_id = 0;
    std::uint32_t index = 0;
    std::uint32_t total = 0;
    WireString chunk;
};

inline WireString EncodeWorkerFrame(std::uint64_t request_id, std::uint32_t index, std::uint32_t total,
                                    const WireString &chunk)
{
    if (request_id == 0 || request_id == UINT64_MAX || total == 0 || total > kMaxFrames || index >= total ||
        chunk.size() > kMaxChunkChars)
        return {};
    static constexpr char kHex[] = "0123456789ABCDEF";
    WireString out(kPacketChars, static_cast<FanyImeWireChar>(0));
    out[0] = L'A';
    out[1] = L'T';
    out[2] = L'1';
    out[3] = L'|';
    for (std::size_t i = 0; i < 16; ++i)
        out[4 + i] = static_cast<FanyImeWireChar>(kHex[(request_id >> ((15 - i) * 4)) & 0xF]);
    out[20] = L'|';
    const unsigned flags = (index == 0 ? 1u : 0u) | (index + 1 == total ? 2u : 0u);
    out[21] = static_cast<FanyImeWireChar>(kHex[flags]);
    out[22] = L'|';
    for (std::size_t i = 0; i < 4; ++i)
        out[23 + i] = static_cast<FanyImeWireChar>(kHex[(total >> ((3 - i) * 4)) & 0xF]);
    out[27] = L'|';
    for (std::size_t i = 0; i < 4; ++i)
        out[28 + i] = static_cast<FanyImeWireChar>(kHex[(index >> ((3 - i) * 4)) & 0xF]);
    out[32] = L'|';
    std::copy(chunk.begin(), chunk.end(), out.begin() + kHeaderChars);
    return out;
}

inline bool ParseHex(const FanyImeWireChar *text, std::size_t count, std::uint64_t &out)
{
    out = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const char ch = NarrowAscii(text[i]);
        unsigned digit = 0;
        if (ch >= '0' && ch <= '9')
            digit = static_cast<unsigned>(ch - '0');
        else if (ch >= 'A' && ch <= 'F')
            digit = static_cast<unsigned>(ch - 'A' + 10);
        else if (ch >= 'a' && ch <= 'f')
            digit = static_cast<unsigned>(ch - 'a' + 10);
        else
            return false;
        out = (out << 4) | digit;
    }
    return true;
}

inline WorkerFrame ParseWorkerFrame(const FanyImeWireChar *data, std::size_t n = kPacketChars)
{
    WorkerFrame frame;
    if (!data || n != kPacketChars || data[0] != L'A' || data[1] != L'T' || data[2] != L'1' || data[3] != L'|' ||
        data[20] != L'|' || data[22] != L'|' || data[27] != L'|' || data[32] != L'|')
        return frame;
    std::uint64_t request_id = 0;
    std::uint64_t flags = 0;
    std::uint64_t total = 0;
    std::uint64_t index = 0;
    if (!ParseHex(data + 4, 16, request_id) || !ParseHex(data + 21, 1, flags) || !ParseHex(data + 23, 4, total) ||
        !ParseHex(data + 28, 4, index))
        return frame;
    if (request_id == 0 || request_id == UINT64_MAX || total == 0 || total > kMaxFrames || index >= total || flags > 3)
        return frame;
    const bool first = (flags & 1u) != 0;
    const bool last = (flags & 2u) != 0;
    if (first != (index == 0) || last != (index + 1 == total))
        return frame;
    std::size_t end = kHeaderChars;
    while (end < n && data[end] != static_cast<FanyImeWireChar>(0))
        ++end;
    if (end == n)
        return frame;
    frame.valid = true;
    frame.request_id = request_id;
    frame.index = static_cast<std::uint32_t>(index);
    frame.total = static_cast<std::uint32_t>(total);
    frame.chunk.assign(data + kHeaderChars, end - kHeaderChars);
    return frame;
}

inline std::vector<WireString> EncodeWorkerFrames(std::uint64_t request_id, const WireString &payload)
{
    std::vector<WireString> frames;
    if (request_id == 0 || request_id == UINT64_MAX || payload.size() > kMaxPayloadChars)
        return frames;
    const std::size_t total = payload.empty() ? 1 : (payload.size() + kMaxChunkChars - 1) / kMaxChunkChars;
    if (total > kMaxFrames)
        return frames;
    for (std::size_t index = 0; index < total; ++index)
    {
        const std::size_t offset = index * kMaxChunkChars;
        const std::size_t length = offset < payload.size() ? (std::min)(kMaxChunkChars, payload.size() - offset) : 0;
        WireString frame = EncodeWorkerFrame(request_id, static_cast<std::uint32_t>(index),
                                             static_cast<std::uint32_t>(total), payload.substr(offset, length));
        if (frame.empty())
        {
            frames.clear();
            return frames;
        }
        frames.push_back(std::move(frame));
    }
    return frames;
}

inline WireString EncodeErrorPayload(const WireString &message)
{
    WireString out(1, L'E');
    out += message.substr(0, kMaxPayloadChars - 1);
    return out;
}

inline WireString EncodeHex(std::uint64_t value, std::size_t digits)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    WireString out(digits, static_cast<FanyImeWireChar>(0));
    for (std::size_t i = 0; i < digits; ++i)
        out[i] = static_cast<FanyImeWireChar>(kHex[(value >> ((digits - 1 - i) * 4)) & 0xF]);
    return out;
}

// Success payload: 'R' followed by records "|lang=HEXLEN:text". The explicit
// length preserves punctuation and non-BMP UTF-16 without escaping.
inline bool EncodeSuccessPayload(const std::vector<std::pair<std::string, WireString>> &translations, WireString &out)
{
    out.assign(1, L'R');
    if (translations.empty())
        return false;
    for (const auto &entry : translations)
    {
        if (entry.first.empty() || entry.first.size() > 16 || entry.second.empty() ||
            entry.second.find(static_cast<FanyImeWireChar>(0)) != WireString::npos || entry.second.size() > 0xFFFFFFFFu)
            return false;
        for (const char ch : entry.first)
            if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-'))
                return false;
        out.push_back(L'|');
        for (const char ch : entry.first)
            out.push_back(static_cast<FanyImeWireChar>(static_cast<unsigned char>(ch)));
        out.push_back(L'=');
        out += EncodeHex(entry.second.size(), 8);
        out.push_back(L':');
        out += entry.second;
        if (out.size() > kMaxPayloadChars)
            return false;
    }
    return true;
}

struct DecodedPayload
{
    bool valid = false;
    bool success = false;
    std::vector<std::pair<std::string, WireString>> translations;
    WireString error;
};

inline DecodedPayload DecodePayload(const WireString &payload)
{
    DecodedPayload out;
    if (payload.empty() || payload.size() > kMaxPayloadChars)
        return out;
    if (payload.front() == L'E')
    {
        out.valid = true;
        out.error = payload.substr(1);
        return out;
    }
    if (payload.front() != L'R')
        return out;
    std::size_t pos = 1;
    while (pos < payload.size())
    {
        if (payload[pos++] != L'|')
            return {};
        std::string language;
        while (pos < payload.size() && payload[pos] != L'=')
        {
            const char ch = NarrowAscii(payload[pos++]);
            if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-') || language.size() >= 16)
                return {};
            language.push_back(ch);
        }
        if (language.empty() || pos >= payload.size() || payload[pos++] != L'=' || pos + 9 > payload.size())
            return {};
        std::uint64_t length = 0;
        if (!ParseHex(payload.data() + pos, 8, length))
            return {};
        pos += 8;
        if (payload[pos++] != L':' || length == 0 || length > payload.size() - pos)
            return {};
        out.translations.emplace_back(std::move(language), payload.substr(pos, static_cast<std::size_t>(length)));
        pos += static_cast<std::size_t>(length);
    }
    if (out.translations.empty())
        return {};
    out.valid = true;
    out.success = true;
    return out;
}

} // namespace FanyImeAiTranslate
