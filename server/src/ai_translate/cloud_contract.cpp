#include "ai_translate/cloud_contract.h"

#include "ai_translate/translation_flow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <sstream>
#include <utility>

namespace AiTranslate
{
namespace
{
constexpr std::size_t kMaxJsonDepth = 48;
constexpr std::size_t kMaxJsonBytes = 512 * 1024;

struct JsonValue
{
    enum class Type
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> array;
    std::map<std::string, JsonValue> object;

    const JsonValue *Find(std::string_view key) const
    {
        if (type != Type::Object)
            return nullptr;
        const auto found = object.find(std::string(key));
        return found == object.end() ? nullptr : &found->second;
    }
};

void AppendUtf8(std::string &out, unsigned code_point)
{
    if (code_point <= 0x7F)
    {
        out.push_back(static_cast<char>(code_point));
    }
    else if (code_point <= 0x7FF)
    {
        out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
    else if (code_point <= 0xFFFF)
    {
        out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

class JsonParser
{
  public:
    explicit JsonParser(std::string_view input) : input_(input)
    {
    }

    bool Parse(JsonValue &out, std::string &error)
    {
        SkipWhitespace();
        if (!ParseValue(out, 0, error))
            return false;
        SkipWhitespace();
        if (pos_ != input_.size())
        {
            error = "unexpected trailing characters at byte " + std::to_string(pos_);
            return false;
        }
        return true;
    }

  private:
    void SkipWhitespace()
    {
        while (pos_ < input_.size() &&
               (input_[pos_] == ' ' || input_[pos_] == '\t' || input_[pos_] == '\r' || input_[pos_] == '\n'))
            ++pos_;
    }

    bool Fail(std::string &error, const std::string &message)
    {
        error = message + " at byte " + std::to_string(pos_);
        return false;
    }

    bool ParseValue(JsonValue &out, std::size_t depth, std::string &error)
    {
        if (depth > kMaxJsonDepth)
            return Fail(error, "JSON nesting is too deep");
        SkipWhitespace();
        if (pos_ >= input_.size())
            return Fail(error, "unexpected end of JSON");
        const char ch = input_[pos_];
        if (ch == '{')
            return ParseObject(out, depth, error);
        if (ch == '[')
            return ParseArray(out, depth, error);
        if (ch == '"')
        {
            out.type = JsonValue::Type::String;
            return ParseString(out.string, error);
        }
        if (ch == 't' && input_.substr(pos_, 4) == "true")
        {
            pos_ += 4;
            out.type = JsonValue::Type::Bool;
            out.boolean = true;
            return true;
        }
        if (ch == 'f' && input_.substr(pos_, 5) == "false")
        {
            pos_ += 5;
            out.type = JsonValue::Type::Bool;
            out.boolean = false;
            return true;
        }
        if (ch == 'n' && input_.substr(pos_, 4) == "null")
        {
            pos_ += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9'))
            return ParseNumber(out, error);
        return Fail(error, "unexpected token");
    }

    bool ParseObject(JsonValue &out, std::size_t depth, std::string &error)
    {
        out.type = JsonValue::Type::Object;
        ++pos_;
        SkipWhitespace();
        if (pos_ < input_.size() && input_[pos_] == '}')
        {
            ++pos_;
            return true;
        }
        while (true)
        {
            SkipWhitespace();
            if (pos_ >= input_.size() || input_[pos_] != '"')
                return Fail(error, "expected object key");
            std::string key;
            if (!ParseString(key, error))
                return false;
            SkipWhitespace();
            if (pos_ >= input_.size() || input_[pos_] != ':')
                return Fail(error, "expected ':' after object key");
            ++pos_;
            JsonValue value;
            if (!ParseValue(value, depth + 1, error))
                return false;
            out.object.insert_or_assign(std::move(key), std::move(value));
            SkipWhitespace();
            if (pos_ >= input_.size())
                return Fail(error, "unterminated object");
            if (input_[pos_] == '}')
            {
                ++pos_;
                return true;
            }
            if (input_[pos_] != ',')
                return Fail(error, "expected ',' or '}'");
            ++pos_;
        }
    }

    bool ParseArray(JsonValue &out, std::size_t depth, std::string &error)
    {
        out.type = JsonValue::Type::Array;
        ++pos_;
        SkipWhitespace();
        if (pos_ < input_.size() && input_[pos_] == ']')
        {
            ++pos_;
            return true;
        }
        while (true)
        {
            JsonValue value;
            if (!ParseValue(value, depth + 1, error))
                return false;
            out.array.push_back(std::move(value));
            SkipWhitespace();
            if (pos_ >= input_.size())
                return Fail(error, "unterminated array");
            if (input_[pos_] == ']')
            {
                ++pos_;
                return true;
            }
            if (input_[pos_] != ',')
                return Fail(error, "expected ',' or ']'");
            ++pos_;
        }
    }

    bool ParseHex4(unsigned &out)
    {
        if (pos_ + 4 > input_.size())
            return false;
        out = 0;
        for (int i = 0; i < 4; ++i)
        {
            const char ch = input_[pos_++];
            out <<= 4;
            if (ch >= '0' && ch <= '9')
                out |= static_cast<unsigned>(ch - '0');
            else if (ch >= 'a' && ch <= 'f')
                out |= static_cast<unsigned>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F')
                out |= static_cast<unsigned>(ch - 'A' + 10);
            else
                return false;
        }
        return true;
    }

    bool ParseString(std::string &out, std::string &error)
    {
        out.clear();
        ++pos_; // opening quote
        while (pos_ < input_.size())
        {
            const unsigned char ch = static_cast<unsigned char>(input_[pos_++]);
            if (ch == '"')
                return true;
            if (ch < 0x20)
                return Fail(error, "unescaped control character in string");
            if (ch != '\\')
            {
                out.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= input_.size())
                return Fail(error, "unterminated string escape");
            const char escaped = input_[pos_++];
            switch (escaped)
            {
            case '"':
            case '\\':
            case '/':
                out.push_back(escaped);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                unsigned first = 0;
                if (!ParseHex4(first))
                    return Fail(error, "invalid unicode escape");
                unsigned code_point = first;
                if (first >= 0xD800 && first <= 0xDBFF)
                {
                    if (pos_ + 2 > input_.size() || input_[pos_] != '\\' || input_[pos_ + 1] != 'u')
                        return Fail(error, "missing low surrogate");
                    pos_ += 2;
                    unsigned second = 0;
                    if (!ParseHex4(second) || second < 0xDC00 || second > 0xDFFF)
                        return Fail(error, "invalid low surrogate");
                    code_point = 0x10000 + ((first - 0xD800) << 10) + (second - 0xDC00);
                }
                else if (first >= 0xDC00 && first <= 0xDFFF)
                {
                    return Fail(error, "unexpected low surrogate");
                }
                AppendUtf8(out, code_point);
                break;
            }
            default:
                return Fail(error, "invalid string escape");
            }
        }
        return Fail(error, "unterminated string");
    }

    bool ParseNumber(JsonValue &out, std::string &error)
    {
        const std::size_t start = pos_;
        if (input_[pos_] == '-')
            ++pos_;
        if (pos_ >= input_.size())
            return Fail(error, "invalid number");
        if (input_[pos_] == '0')
        {
            ++pos_;
        }
        else if (input_[pos_] >= '1' && input_[pos_] <= '9')
        {
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9')
                ++pos_;
        }
        else
        {
            return Fail(error, "invalid number");
        }
        if (pos_ < input_.size() && input_[pos_] == '.')
        {
            ++pos_;
            if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
                return Fail(error, "invalid fraction");
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9')
                ++pos_;
        }
        if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E'))
        {
            ++pos_;
            if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-'))
                ++pos_;
            if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
                return Fail(error, "invalid exponent");
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9')
                ++pos_;
        }
        const std::string token(input_.substr(start, pos_ - start));
        char *end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || *end != '\0' || !std::isfinite(value))
            return Fail(error, "number out of range");
        out.type = JsonValue::Type::Number;
        out.number = value;
        return true;
    }

    std::string_view input_;
    std::size_t pos_ = 0;
};

bool ParseJson(std::string_view text, JsonValue &out, std::string &error)
{
    if (text.size() > kMaxJsonBytes)
    {
        error = "JSON payload is too large";
        return false;
    }
    JsonParser parser(text);
    return parser.Parse(out, error);
}

std::string StripMarkdownFence(std::string text)
{
    text = TrimAscii(text);
    if (text.rfind("```", 0) != 0)
        return text;
    const std::size_t newline = text.find('\n');
    if (newline == std::string::npos)
        return text;
    text.erase(0, newline + 1);
    const std::size_t closing = text.rfind("```");
    if (closing != std::string::npos)
        text.erase(closing);
    return TrimAscii(text);
}

bool HasControlOrWhitespace(std::string_view text)
{
    for (const unsigned char ch : text)
    {
        if (ch <= 0x20 || ch == 0x7F)
            return true;
    }
    return false;
}

std::string DisplayLanguage(const std::string &code)
{
    if (const auto *info = FindLanguage(code))
        return std::string(info->english_name) + " (" + info->code + ")";
    return code;
}
} // namespace

std::string JsonEscape(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 16);
    for (const unsigned char ch : text)
    {
        switch (ch)
        {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20)
            {
                static constexpr char kHex[] = "0123456789abcdef";
                out += "\\u00";
                out.push_back(kHex[(ch >> 4) & 0x0F]);
                out.push_back(kHex[ch & 0x0F]);
            }
            else
            {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

CloudConfig DefaultCloudConfig()
{
    return CloudConfig{};
}

bool IsLoopbackCloudEndpoint(std::string_view endpoint)
{
    std::string value = LowerAscii(TrimAscii(endpoint));
    const std::size_t scheme = value.find("://");
    if (scheme == std::string::npos)
        return false;
    std::string_view rest(value);
    rest.remove_prefix(scheme + 3);
    const std::size_t slash = rest.find('/');
    const std::string_view authority = rest.substr(0, slash);
    const std::size_t at = authority.rfind('@');
    std::string_view host_port = at == std::string_view::npos ? authority : authority.substr(at + 1);
    if (host_port.empty())
        return false;
    if (host_port.front() == '[')
    {
        const std::size_t close = host_port.find(']');
        return close != std::string_view::npos && host_port.substr(0, close + 1) == "[::1]" &&
               (close + 1 == host_port.size() || host_port[close + 1] == ':');
    }
    const std::size_t colon = host_port.find(':');
    const std::string_view host = colon == std::string_view::npos ? host_port : host_port.substr(0, colon);
    return host == "localhost" || host == "127.0.0.1";
}

bool IsAllowedCloudEndpoint(std::string_view endpoint, std::string &error)
{
    error.clear();
    const std::string value = TrimAscii(endpoint);
    if (value.empty())
    {
        error = "接口地址为空";
        return false;
    }
    if (HasControlOrWhitespace(value) || value.find('#') != std::string::npos || value.find('\\') != std::string::npos)
    {
        error = "接口地址包含不允许的字符";
        return false;
    }
    const std::string lowered = LowerAscii(value);
    const bool https = lowered.rfind("https://", 0) == 0;
    const bool http = lowered.rfind("http://", 0) == 0;
    if (!https && !http)
    {
        error = "接口地址必须使用 https://；本机服务可使用 http://localhost 或 127.0.0.1";
        return false;
    }
    const std::size_t scheme_end = lowered.find("://") + 3;
    const std::size_t slash = lowered.find('/', scheme_end);
    const std::string authority =
        lowered.substr(scheme_end, slash == std::string::npos ? std::string::npos : slash - scheme_end);
    if (authority.empty() || authority.front() == ':' || authority.find('@') != std::string::npos)
    {
        error = "接口地址缺少主机名或包含凭据";
        return false;
    }
    if (http && !IsLoopbackCloudEndpoint(value))
    {
        error = "非本机接口必须使用 https://";
        return false;
    }
    return true;
}

bool ValidateCloudConfig(const CloudConfig &config, std::string &error)
{
    error.clear();
    if (!config.enabled)
    {
        error = "云端翻译尚未启用";
        return false;
    }
    const std::string provider = LowerAscii(TrimAscii(config.provider));
    if (provider.empty())
    {
        error = "未选择翻译服务商";
        return false;
    }
    const std::string model = TrimAscii(config.model);
    if (model.empty() || model.size() > 200)
    {
        error = "模型名称为空或过长";
        return false;
    }
    if (!IsAllowedCloudEndpoint(config.endpoint, error))
        return false;
    if (provider != "ollama")
    {
        const std::string token = TrimAscii(config.api_key);
        if (token.empty() || (token.front() == '<' && token.back() == '>'))
        {
            error = "请先填写有效的 API Key";
            return false;
        }
    }
    const std::string json_mode = LowerAscii(TrimAscii(config.json_mode));
    if (!json_mode.empty() && json_mode != "auto" && json_mode != "force" && json_mode != "off")
    {
        error = "json_mode 只能是 auto、force 或 off";
        return false;
    }
    return true;
}

std::string BuildRealtimeTranslationRequestJson(const CloudConfig &config, std::string_view source,
                                                const std::vector<std::string> &target_languages,
                                                const std::vector<const IndustryTerm *> &matched_terms,
                                                std::string *error)
{
    std::string local_error;
    std::string &out_error = error ? *error : local_error;
    out_error.clear();
    if (!ValidateCloudConfig(config, out_error))
        return {};
    const std::string trimmed_source = TrimAscii(source);
    if (trimmed_source.empty() || trimmed_source.size() > kMaxRealtimeSourceBytes)
    {
        out_error = "原文为空或超过长度限制";
        return {};
    }

    const std::vector<std::string> languages = NormalizeLanguageList(target_languages);
    std::string system = "你是 AITranslateIME 的实时翻译引擎。把用户给出的原文翻译为全部目标语言。"
                         "要求：忠实、自然、简洁，保留数字、链接、占位符和游戏专有名词；"
                         "Dota 2 术语优先采用下方给出的社区通用译名。"
                         "只输出一个合法 JSON 对象，不要 Markdown、解释或额外字段："
                         R"({"translations":{"<语言代码>":"译文"}})";
    if (!matched_terms.empty())
    {
        system += "。命中的行业术语（仅在原文出现时适用）：";
        for (const IndustryTerm *term : matched_terms)
        {
            if (!term)
                continue;
            system += term->english + " => " + term->chinese;
            if (!term->russian.empty())
                system += " / ru:" + term->russian;
            system += "；";
        }
    }
    std::string language_list;
    for (const auto &language : languages)
    {
        if (!language_list.empty())
            language_list += ", ";
        language_list += DisplayLanguage(language);
    }
    if (!matched_terms.empty() && system.size() >= 3 && system.compare(system.size() - 3, 3, "；") == 0)
        system.erase(system.size() - 3);
    system += "。目标语言：" + language_list + "。每个目标语言都必须返回非空译文。";

    std::string user = R"({"source":")" + JsonEscape(trimmed_source) + R"(","target_languages":[)";
    for (std::size_t i = 0; i < languages.size(); ++i)
    {
        if (i != 0)
            user += ',';
        user.push_back('"');
        user += JsonEscape(languages[i]);
        user.push_back('"');
    }
    user += "]}";

    const std::string json_mode = LowerAscii(TrimAscii(config.json_mode));
    const bool include_response_format =
        json_mode == "force" || (json_mode != "off" && !IsLoopbackCloudEndpoint(config.endpoint));
    std::string body = "{\"model\":\"" + JsonEscape(TrimAscii(config.model)) + "\",\"stream\":false,\"temperature\":0";
    if (include_response_format)
        body += ",\"response_format\":{\"type\":\"json_object\"}";
    body += ",\"messages\":[{\"role\":\"system\",\"content\":\"" + JsonEscape(system) +
            "\"},{\"role\":\"user\",\"content\":\"" + JsonEscape(user) + "\"}]}";
    return body;
}

bool ExtractAssistantContent(std::string_view response_json, std::string &content, std::string &error)
{
    content.clear();
    error.clear();
    JsonValue root;
    if (!ParseJson(response_json, root, error))
        return false;
    if (root.type != JsonValue::Type::Object)
    {
        error = "Chat Completions response is not a JSON object";
        return false;
    }
    if (const JsonValue *provider_error = root.Find("error"))
    {
        const JsonValue *message = provider_error->Find("message");
        error = message && message->type == JsonValue::Type::String && !message->string.empty()
                    ? "provider error: " + message->string
                    : "provider returned an error object";
        return false;
    }
    const JsonValue *choices = root.Find("choices");
    if (!choices || choices->type != JsonValue::Type::Array || choices->array.empty())
    {
        error = "response has no choices";
        return false;
    }
    const JsonValue *message = choices->array.front().Find("message");
    const JsonValue *value = message ? message->Find("content") : nullptr;
    if (!value || value->type != JsonValue::Type::String)
    {
        error = "response has no assistant content";
        return false;
    }
    content = value->string;
    return true;
}

ParsedTranslations ParseRealtimeTranslationContent(std::string_view content,
                                                   const std::vector<std::string> &requested_languages)
{
    ParsedTranslations result;
    const std::vector<std::string> requested = NormalizeLanguageList(requested_languages);
    const std::string stripped = StripMarkdownFence(std::string(content));
    if (stripped.empty())
    {
        result.error = "assistant content is empty";
        return result;
    }
    JsonValue root;
    if (!ParseJson(stripped, root, result.error))
        return result;
    if (root.type != JsonValue::Type::Object)
    {
        result.error = "translation content must be a JSON object";
        return result;
    }
    const JsonValue *translations = root.Find("translations");
    if (!translations || translations->type != JsonValue::Type::Object)
    {
        result.error = "translation content is missing translations object";
        return result;
    }
    std::map<std::string, std::string> parsed;
    for (const auto &language : requested)
    {
        const JsonValue *value = translations->Find(language);
        if (!value || value->type != JsonValue::Type::String)
        {
            result.error = "missing translation for " + language;
            return result;
        }
        const std::string translated = TrimAscii(value->string);
        if (translated.empty())
        {
            result.error = "empty translation for " + language;
            return result;
        }
        parsed.emplace(language, translated);
    }
    result.ok = true;
    result.translations = std::move(parsed);
    result.error.clear();
    return result;
}

ParsedTranslations ParseRealtimeTranslationResponse(std::string_view response_json,
                                                    const std::vector<std::string> &requested_languages)
{
    std::string content;
    std::string error;
    if (!ExtractAssistantContent(response_json, content, error))
    {
        ParsedTranslations failed;
        failed.error = std::move(error);
        return failed;
    }
    return ParseRealtimeTranslationContent(content, requested_languages);
}
} // namespace AiTranslate
