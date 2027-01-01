#include "ai_translate/cloud_contract.h"
#include "ai_translate/draft_session.h"
#include "ai_translate/language_catalog.h"
#include "ai_translate/provider.h"
#include "ai_translate/term_catalog.h"
#include "ai_translate/translation_flow.h"

#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef AITRANSLATE_REPO_ROOT
#define AITRANSLATE_REPO_ROOT "."
#endif

namespace
{
int g_failures = 0;

#define CHECK(expression)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(expression))                                                                                             \
        {                                                                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #expression "\n";                           \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

std::string ReadFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

AiTranslate::SessionContext MakeContext()
{
    return {0x100000002ULL, 7, 101, 3};
}

std::map<std::string, std::string> CompleteBatch(const AiTranslate::TranslationFlow &flow)
{
    std::map<std::string, std::string> batch;
    for (const auto &language : flow.Languages())
        batch[language] = "text-" + language;
    return batch;
}

AiTranslate::TermCatalog LoadDotaCatalog(std::string &error)
{
    AiTranslate::TermCatalog catalog;
    const std::string path = std::string(AITRANSLATE_REPO_ROOT) + "/resources/industry/game/dota2.tsv";
    const std::string text = ReadFile(path);
    if (text.empty())
    {
        error = "cannot read " + path;
        return catalog;
    }
    if (!AiTranslate::ParseTermCatalog(text, catalog, error))
        return catalog;
    return catalog;
}

void TestLanguages()
{
    using namespace AiTranslate;
    const auto defaults = DefaultLanguageList();
    CHECK((defaults == std::vector<std::string>{"en", "fr", "ru", "de", "ja", "ko"}));
    const auto cleaned = NormalizeLanguageList({" FR ", "english", "fr", "xx", "ja", "EN", "de", "ru", "ko"});
    CHECK((cleaned == std::vector<std::string>{"fr", "en", "ja", "de", "ru", "ko"}));
    CHECK((NormalizeLanguageList({}) == std::vector<std::string>{"en"}));
    CHECK((NormalizeLanguageList({"xxx", ""}) == std::vector<std::string>{"en"}));
    CHECK((NormalizeLanguageList({"Chinese", "zh-CN", "ja"}) == std::vector<std::string>{"zh", "ja"}));
    CHECK(FindLanguage("ko") != nullptr && FindLanguage("ko")->chinese_name == std::string("韩语"));
}

void TestFlowSequencing()
{
    using namespace AiTranslate;
    TranslationFlow flow;
    CHECK((flow.Languages() == DefaultLanguageList()));
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::PassThrough);
    CHECK(flow.OnCommit(MakeContext(), "ignored").action == FlowAction::PassThrough);
    CHECK(flow.State() == FlowState::Idle);

    flow.SetEnabled(true);
    const SessionContext context = MakeContext();
    FlowDecision commit = flow.OnCommit(context, "你好，世界");
    CHECK(commit.action == FlowAction::CaptureSelection);
    CHECK(flow.State() == FlowState::SourceSelected);
    CHECK(flow.Source() == "你好，世界");
    CHECK(flow.Context() == context);
    CHECK(flow.OnKey(FlowKey::Down).action == FlowAction::CancelSelectionAndPassThrough);
    CHECK(flow.State() == FlowState::Idle);
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::PassThrough);

    CHECK(flow.OnCommit(context, "hello").action == FlowAction::CaptureSelection);
    const std::uint64_t generation = flow.Generation();
    FlowDecision opened = flow.OnKey(FlowKey::Enter);
    CHECK(opened.action == FlowAction::ShowPicker);
    CHECK(opened.generation == generation);
    CHECK(opened.highlighted == 0 && opened.target == std::string("en"));
    CHECK(flow.State() == FlowState::PickerOpen);

    FlowDecision up = flow.OnKey(FlowKey::Up);
    CHECK(up.action == FlowAction::MoveHighlight && up.target == std::string("ko"));
    up = flow.OnKey(FlowKey::Up);
    CHECK(up.target == std::string("ja"));
    FlowDecision down = flow.OnKey(FlowKey::Down);
    CHECK(down.target == std::string("ko"));
    down = flow.OnKey(FlowKey::Down);
    CHECK(down.target == std::string("en"));
    down = flow.OnKey(FlowKey::Down);
    CHECK(down.target == std::string("fr"));

    const auto batch = CompleteBatch(flow);
    FlowDecision arrived = flow.OnTranslationsReady(generation, context, "hello", false, batch);
    CHECK(arrived.action == FlowAction::TranslationsReady);
    FlowDecision applied = flow.OnKey(FlowKey::Enter);
    CHECK(applied.action == FlowAction::ApplyTranslation);
    CHECK(applied.target == std::string("fr") && applied.text == std::string("text-fr"));
    CHECK(flow.State() == FlowState::Idle);
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::PassThrough);
    CHECK(flow.OnTranslationsReady(generation, context, "hello", false, batch).action == FlowAction::StaleDiscarded);
}

void TestPendingConfirmAppliesOnce()
{
    using namespace AiTranslate;
    TranslationFlow flow(DefaultLanguageList(), true);
    const SessionContext context = MakeContext();
    CHECK(flow.OnCommit(context, "need bkb").action == FlowAction::CaptureSelection);
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
    const std::uint64_t generation = flow.Generation();
    CHECK(flow.OnKey(FlowKey::Down).target == std::string("fr"));
    FlowDecision confirm = flow.OnKey(FlowKey::Enter);
    CHECK(confirm.action == FlowAction::Consume);
    CHECK(confirm.target == std::string("fr"));
    CHECK(flow.State() == FlowState::Applying);
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::Consume);
    CHECK(flow.OnKey(FlowKey::Up).action == FlowAction::Consume);
    CHECK(flow.State() == FlowState::Applying);

    const auto batch = CompleteBatch(flow);
    FlowDecision applied = flow.OnTranslationsReady(generation, context, "need bkb", false, batch);
    CHECK(applied.action == FlowAction::ApplyTranslation);
    CHECK(applied.target == std::string("fr") && applied.text == std::string("text-fr"));
    CHECK(flow.State() == FlowState::Idle);
    CHECK(flow.OnTranslationsReady(generation, context, "need bkb", false, batch).action == FlowAction::StaleDiscarded);
}

void TestStaleResultsAndModifiers()
{
    using namespace AiTranslate;
    const SessionContext base = MakeContext();
    const std::vector<SessionContext> changed = {
        {base.client_id + 1, base.activation_epoch, base.focus_token, base.composition_epoch},
        {base.client_id, base.activation_epoch + 1, base.focus_token, base.composition_epoch},
        {base.client_id, base.activation_epoch, base.focus_token + 1, base.composition_epoch},
        {base.client_id, base.activation_epoch, base.focus_token, base.composition_epoch + 1},
    };
    for (const SessionContext &live : changed)
    {
        TranslationFlow flow(DefaultLanguageList(), true);
        CHECK(flow.OnCommit(base, "原文").action == FlowAction::CaptureSelection);
        CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
        const auto generation = flow.Generation();
        CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::Consume);
        const FlowDecision result = flow.OnTranslationsReady(generation, live, "原文", false, CompleteBatch(flow));
        CHECK(result.action == FlowAction::StaleDiscarded);
        CHECK(result.action != FlowAction::ApplyTranslation);
        CHECK(flow.State() == FlowState::Idle);
    }

    {
        TranslationFlow flow(DefaultLanguageList(), true);
        CHECK(flow.OnCommit(base, "原文").action == FlowAction::CaptureSelection);
        CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
        const auto generation = flow.Generation();
        CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::Consume);
        const FlowDecision result = flow.OnTranslationsReady(generation, base, "原文变了", false, CompleteBatch(flow));
        CHECK(result.action == FlowAction::StaleDiscarded && flow.State() == FlowState::Idle);

        TranslationFlow sensitive_flow(DefaultLanguageList(), true);
        CHECK(sensitive_flow.OnCommit(base, "密码").action == FlowAction::CaptureSelection);
        CHECK(sensitive_flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
        const auto token = sensitive_flow.Generation();
        CHECK(sensitive_flow.OnKey(FlowKey::Enter).action == FlowAction::Consume);
        CHECK(sensitive_flow.OnTranslationsReady(token, base, "密码", true, CompleteBatch(sensitive_flow)).action ==
              FlowAction::StaleDiscarded);
        CHECK(sensitive_flow.State() == FlowState::Idle);

        TranslationFlow cancel_flow(DefaultLanguageList(), true);
        CHECK(cancel_flow.OnCommit(base, "原文").action == FlowAction::CaptureSelection);
        CHECK(cancel_flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
        const auto old = cancel_flow.Generation();
        CHECK(cancel_flow.OnKey(FlowKey::Escape).action == FlowAction::CancelSelection);
        CHECK(cancel_flow.OnTranslationsReady(old, base, "原文", false, CompleteBatch(cancel_flow)).action ==
              FlowAction::StaleDiscarded);

        CHECK(cancel_flow.OnCommit(base, "second").action == FlowAction::CaptureSelection);
        const auto before_modifier = cancel_flow.Generation();
        CHECK(cancel_flow.OnKey(FlowKey::Enter, true).action == FlowAction::CancelSelectionAndPassThrough);
        CHECK(cancel_flow.State() == FlowState::Idle);
        CHECK(cancel_flow.OnTranslationsReady(before_modifier, base, "second", false, CompleteBatch(cancel_flow))
                  .action == FlowAction::StaleDiscarded);
        CHECK(cancel_flow.OnKey(FlowKey::Enter).action == FlowAction::PassThrough);

        CHECK(cancel_flow.OnCommit(base, "", false).action == FlowAction::PassThrough);
        CHECK(cancel_flow.OnCommit(base, "secret", true).action == FlowAction::PassThrough);
    }
}

void TestFailureAndRetry()
{
    using namespace AiTranslate;
    TranslationFlow flow(DefaultLanguageList(), true);
    const SessionContext context = MakeContext();
    CHECK(flow.OnCommit(context, "retry me").action == FlowAction::CaptureSelection);
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::ShowPicker);
    const auto first = flow.Generation();
    CHECK(flow.OnKey(FlowKey::Enter).action == FlowAction::Consume);
    const FlowDecision failed = flow.OnTranslationFailed(first, "network timeout");
    CHECK(failed.action == FlowAction::ShowError);
    CHECK(failed.message == std::string("network timeout"));
    CHECK(flow.State() == FlowState::PickerOpen);
    CHECK(flow.LastError() == std::string("network timeout"));
    CHECK(flow.OnTranslationsReady(first, context, "retry me", false, CompleteBatch(flow)).action ==
          FlowAction::StaleDiscarded);

    const FlowDecision retry = flow.OnKey(FlowKey::Enter);
    CHECK(retry.action == FlowAction::RequestTranslation);
    CHECK(retry.generation != first);
    CHECK(flow.State() == FlowState::Applying);
    auto partial = CompleteBatch(flow);
    partial.erase("ko");
    const FlowDecision incomplete =
        flow.OnTranslationsReady(retry.generation.value(), context, "retry me", false, partial);
    CHECK(incomplete.action == FlowAction::ShowError);
    CHECK(flow.State() == FlowState::PickerOpen);
    CHECK(incomplete.action != FlowAction::ApplyTranslation);

    const FlowDecision retry2 = flow.OnKey(FlowKey::Enter);
    CHECK(retry2.action == FlowAction::RequestTranslation);
    auto full = CompleteBatch(flow);
    full["en"] = "  Retried  ";
    const FlowDecision applied = flow.OnTranslationsReady(retry2.generation.value(), context, "retry me", false, full);
    CHECK(applied.action == FlowAction::ApplyTranslation);
    CHECK(applied.target == std::string("en") && applied.text == std::string("Retried"));
    CHECK(flow.State() == FlowState::Idle);
}

void TestTermCatalogAndCloudContract()
{
    using namespace AiTranslate;
    std::string error;
    TermCatalog catalog = LoadDotaCatalog(error);
    CHECK(error.empty());
    CHECK(catalog.terms.size() >= 80);
    CHECK(IsValidIndustryCategory("hero") && !IsValidIndustryCategory("unknown"));

    const auto matches = MatchIndustryTerms(catalog, "I need BKB and Aegis before Roshan; mid is missing, gg");
    bool saw_bkb = false;
    bool saw_aegis = false;
    bool saw_roshan = false;
    bool saw_mid = false;
    bool saw_missing = false;
    for (const IndustryTerm *term : matches)
    {
        saw_bkb = saw_bkb || term->code == "bkb";
        saw_aegis = saw_aegis || term->code == "aegis";
        saw_roshan = saw_roshan || term->code == "roshan";
        saw_mid = saw_mid || term->code == "mid";
        saw_missing = saw_missing || term->code == "missing";
    }
    CHECK(saw_bkb && saw_aegis && saw_mid && saw_missing);
    CHECK(saw_roshan);
    const auto no_false_positive = MatchIndustryTerms(catalog, "This is a normal sentence about a keyboard.");
    CHECK(no_false_positive.empty());

    CloudConfig config;
    CHECK(!ValidateCloudConfig(config, error));
    config.enabled = true;
    config.api_key = "sk-test";
    CHECK(ValidateCloudConfig(config, error));

    const auto term_matches = MatchIndustryTerms(catalog, "Buy BKB before Roshan and group up");
    const std::string body = BuildRealtimeTranslationRequestJson(config, "Buy \"BKB\" before Roshan\nand group up",
                                                                 {"en", "fr"}, term_matches, &error);
    CHECK(error.empty());
    CHECK(!body.empty());
    CHECK(body.find("\"model\":\"deepseek-v4-flash\"") != std::string::npos);
    CHECK(body.find("\"response_format\":{\"type\":\"json_object\"}") != std::string::npos);
    CHECK(body.find("Black King Bar => 黑皇杖") != std::string::npos);
    CHECK(body.find("目标语言：English (en), French (fr)") != std::string::npos);
    CHECK(body.find("Lion => 莱恩") == std::string::npos);

    CloudConfig local = config;
    local.provider = "ollama";
    local.api_key.clear();
    local.endpoint = "http://localhost:11434/v1/chat/completions";
    local.model = "qwen3:8b";
    local.json_mode = "auto";
    CHECK(ValidateCloudConfig(local, error));
    const std::string local_body = BuildRealtimeTranslationRequestJson(local, "你好", {"en"}, {});
    CHECK(local_body.find("response_format") == std::string::npos);
    local.json_mode = "force";
    CHECK(BuildRealtimeTranslationRequestJson(local, "你好", {"en"}, {}).find("response_format") != std::string::npos);
    config.json_mode = "off";
    CHECK(BuildRealtimeTranslationRequestJson(config, "你好", {"en"}, {}).find("response_format") == std::string::npos);

    CHECK(IsAllowedCloudEndpoint("https://api.deepseek.com/chat/completions", error));
    CHECK(IsAllowedCloudEndpoint("http://127.0.0.1:8000/v1/chat/completions", error));
    CHECK(IsAllowedCloudEndpoint("http://[::1]:11434/v1/chat/completions", error));
    CHECK(!IsAllowedCloudEndpoint("http://example.com/v1/chat/completions", error));
    CHECK(!IsAllowedCloudEndpoint("https://user:pass@example.com/v1/chat/completions", error));
    CHECK(!IsAllowedCloudEndpoint("ftp://example.com/file", error));

    CloudConfig no_key = config;
    no_key.json_mode = "auto";
    no_key.api_key = "<YOUR_OWN_DEEPSEEK_TOKEN>";
    CHECK(!ValidateCloudConfig(no_key, error));
    CloudConfig bad_endpoint = config;
    bad_endpoint.endpoint = "http://remote.example/v1/chat/completions";
    CHECK(!ValidateCloudConfig(bad_endpoint, error));

    LocalPostTrainedProvider local_provider;
    CHECK(local_provider.Kind() == ProviderKind::LocalPostTrained);
    CHECK(local_provider.State() == ProviderState::NotInstalled);
    TranslationOutcome local_outcome = local_provider.Translate({});
    CHECK(!local_outcome.ok && local_outcome.state == ProviderState::NotInstalled);
}

void TestResponseParsing()
{
    using namespace AiTranslate;
    const std::string response =
        R"({"id":"x","choices":[{"message":{"role":"assistant","content":"{\"translations\":{\"en\":\" Hello \",\"fr\":\"Bonjour\"}}"}}]})";
    ParsedTranslations parsed = ParseRealtimeTranslationResponse(response, {"en", "fr"});
    CHECK(parsed.ok);
    CHECK(parsed.translations["en"] == std::string("Hello") && parsed.translations["fr"] == std::string("Bonjour"));

    const std::string fenced = "```json\n{\"translations\":{\"en\":\"Hi\",\"fr\":\"Salut\"}}\n```";
    parsed = ParseRealtimeTranslationContent(fenced, {"en", "fr"});
    CHECK(parsed.ok && parsed.translations["fr"] == std::string("Salut"));

    parsed =
        ParseRealtimeTranslationContent(R"({"translations":{"en":"\u4f60\u597d","fr":"\ud83d\ude00"}})", {"en", "fr"});
    CHECK(parsed.ok);
    CHECK(parsed.translations["en"] == std::string("你好"));
    CHECK(parsed.translations["fr"] == std::string("\xF0\x9F\x98\x80"));

    CHECK(!ParseRealtimeTranslationContent(R"({"translations":{"en":"Hello"}})", {"en", "fr"}).ok);
    CHECK(!ParseRealtimeTranslationContent(R"({"translations":{"en":"Hello","fr":"  "}})", {"en", "fr"}).ok);
    CHECK(!ParseRealtimeTranslationContent("not json", {"en"}).ok);
    CHECK(!ParseRealtimeTranslationContent(R"(["Hello"])", {"en"}).ok);
    CHECK(!ParseRealtimeTranslationContent(R"({"translations":{"en":1,"fr":"Bonjour"}})", {"en", "fr"}).ok);

    std::string content;
    std::string error;
    CHECK(!ExtractAssistantContent(R"({"error":{"message":"invalid api key"}})", content, error));
    CHECK(error == std::string("provider error: invalid api key"));
    CHECK(!ExtractAssistantContent(R"({"choices":[]})", content, error));
    CHECK(!ExtractAssistantContent("{", content, error));
}

void TestDraftSession()
{
    AiTranslate::DraftSession draft;
    draft.Activate(11, 21);
    CHECK(draft.Append(11, 21, L"\u4f60\u597d"));
    CHECK(draft.Append(11, 21, L"\u4e16\u754c"));
    CHECK(draft.Text() == L"\u4f60\u597d\u4e16\u754c");

    // A different focus activation starts a fresh draft.
    draft.Activate(11, 22);
    CHECK(draft.Text().empty());
    draft.Append(11, 22, L"mid");
    draft.ClearFor(11, 21);
    CHECK(draft.Text() == L"mid");
    draft.ClearFor(11, 22);
    CHECK(draft.Text().empty());

    CHECK(!draft.Append(11, 22, L"bad\nline"));
    CHECK(!draft.Append(11, 22, std::wstring(AiTranslate::DraftSession::kMaxDraftUnits + 1, L'x')));

    draft.Activate(11, 23);
    CHECK(draft.Append(11, 23, L"\u6d4b\u8bd5"));
    CHECK(draft.Replace(11, 23, L"\u6d4b\u8bd5\uff0c"));
    CHECK(draft.Text() == L"\u6d4b\u8bd5\uff0c");
    CHECK(!draft.Replace(11, 24, L"other"));
    CHECK(draft.Text() == L"\u6d4b\u8bd5\uff0c");
    CHECK(!draft.Replace(11, 23, L"bad\nline"));
    CHECK(!draft.Replace(11, 23, L""));
    CHECK(!draft.Replace(11, 23, std::wstring(AiTranslate::DraftSession::kMaxDraftUnits + 1, L'x')));
    CHECK(draft.Replace(11, 23, L"\u6d4b\u8bd5"));
    CHECK(draft.Text() == L"\u6d4b\u8bd5");
    draft.ClearAll();
    CHECK(draft.Text().empty());
}
} // namespace

int main(int argc, char **argv)
{
    if (argc == 3 && std::string(argv[1]) == "--print-request")
    {
        std::string error;
        AiTranslate::TermCatalog catalog = LoadDotaCatalog(error);
        if (!error.empty())
        {
            std::cerr << error << "\n";
            return 1;
        }
        AiTranslate::CloudConfig config;
        config.enabled = true;
        config.api_key = "sk-test";
        const auto matches = AiTranslate::MatchIndustryTerms(catalog, argv[2]);
        const std::string body =
            AiTranslate::BuildRealtimeTranslationRequestJson(config, argv[2], {"en", "fr"}, matches, &error);
        if (!error.empty())
        {
            std::cerr << error << "\n";
            return 1;
        }
        std::cout << body;
        return 0;
    }

    TestLanguages();
    TestFlowSequencing();
    TestPendingConfirmAppliesOnce();
    TestStaleResultsAndModifiers();
    TestFailureAndRetry();
    TestTermCatalogAndCloudContract();
    TestResponseParsing();
    TestDraftSession();
    if (g_failures != 0)
    {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "aitranslate portable tests: PASS\n";
    return 0;
}
