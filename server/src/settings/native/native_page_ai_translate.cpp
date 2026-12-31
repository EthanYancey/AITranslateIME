#include "settings/native/native_page_voice_fields.h"

#include "msimeui/DeviceResources.h"
#include "msimeui/Scene.h"
#include "msimeui/Window.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <vector>

// AITranslateIME 的实时翻译模块。位置固定在设置侧栏「词库」下方；
// 与「整句与云候选」中的 AI 联想、候选词翻译完全分开。
namespace native_settings
{
using namespace voice_fields;

namespace
{
std::shared_ptr<Column> Card(std::initializer_list<VisualPtr> children)
{
    auto column = std::make_shared<Column>(8.0f);
    for (const auto &child : children)
        column->Add(child);
    return column;
}

std::shared_ptr<Dropdown> GridDropdown(std::vector<DropdownOption> options)
{
    return std::make_shared<Dropdown>(std::move(options), Dropdown::Options{});
}

std::vector<std::string> ParseLanguageCodes(const std::wstring &text)
{
    const std::string utf8 = Narrow(text);
    std::vector<std::string> codes;
    std::string current;
    const auto flush = [&]() {
        if (!current.empty())
        {
            codes.push_back(current);
            current.clear();
        }
    };
    for (const char ch : utf8)
    {
        if (ch == ',' || ch == ';' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            flush();
        else
            current.push_back(ch);
    }
    flush();
    return codes;
}

std::wstring FormatLanguageCodes(const SettingsModel &model)
{
    const Json *languages = model.Find("ai_translate.languages");
    if (!languages || !languages->is_array())
        return L"en, fr, ru, de, ja, ko";
    std::wstring out;
    for (const auto &item : *languages)
    {
        if (!item.is_string())
            continue;
        if (!out.empty())
            out += L", ";
        out += Widen(item.get<std::string>());
    }
    return out.empty() ? std::wstring(L"en") : out;
}

std::shared_ptr<TextField> LanguageField(PageContext &context)
{
    TextField::Options options;
    options.monospace = true;
    options.placeholder = L"en, fr, ru, de, ja, ko";
    auto field = std::make_shared<TextField>(options);
    SettingsModel *model = &context.model;
    field->SetText(FormatLanguageCodes(*model));
    field->SetOnCommit(
        [model](const std::wstring &text) { model->Update("ai_translate.languages", ParseLanguageCodes(text)); });
    std::weak_ptr<TextField> weak = field;
    context.OnConfig([weak, model]() {
        if (auto locked = weak.lock())
        {
            // 后端会规范化无效/重复代码；下一次快照会把清洗后的顺序写回来。
            if (model->Find("ai_translate.languages") != nullptr)
                locked->SetText(FormatLanguageCodes(*model));
        }
    });
    return field;
}

std::shared_ptr<TextField> ApiKeyField(PageContext &context)
{
    TextField::Options options;
    options.height = 32.0f;
    options.password = true;
    options.revealButton = true;
    options.monospace = true;
    auto field = std::make_shared<TextField>(options);
    SettingsModel *model = &context.model;
    field->SetOnCommit([model](const std::wstring &text) {
        const std::string key = Narrow(Trim(text));
        if (key.empty())
            return;
        model->UpdateSecret("ai_translate.api_key", key);
    });
    std::weak_ptr<TextField> weak = field;
    context.OnConfig([weak, model]() {
        if (auto locked = weak.lock())
        {
            locked->SetText(L"");
            locked->SetPlaceholder(model->GetBool("ai_translate.api_key_set") ? L"已保存，留空保持不变"
                                                                              : L"请输入 API Key");
        }
    });
    return field;
}
} // namespace

VisualPtr BuildAiTranslatePage(PageContext &context)
{
    PageBuilder page(L"AI 翻译");

    // 状态与总开关。默认关闭，因此上游输入法的所有按键与候选行为保持不变。
    {
        auto enabled = BindToggle(context, "ai_translate.enabled");
        auto row = MakeRow(
            L"启用实时翻译",
            L"开启后，上屏原文进入选区；再按回车打开语言下拉，上下选择，确认回车用译文替换。下次回车交还给宿主。",
            enabled);
        auto privacy = MakeFadedCaption(
            L"只有打开语言下拉后才会把原文发给你配置的云端服务商。焦点、输入框或选区原文变化后，迟到结果会作废；"
            L"宿主标记的密码/敏感输入框不会发送。关闭总开关即可停止。");
        page.AddSection(Card({row, privacy}));
    }

    // 云端翻译：采用 OpenAI 兼容 Chat Completions，配置与 AI 联想独立。
    {
        auto header = std::make_shared<Column>(4.0f);
        header->Add(MakeTitle(L"云端翻译"));
        header->Add(MakeFadedCaption(L"OpenAI 兼容接口。默认 DeepSeek；也可选 OpenAI、本机 Ollama 或自定义网关。"
                                     L"本机服务可不填 API Key，远端接口必须使用 HTTPS。"));

        auto grid = std::make_shared<FormGrid>();
        auto provider = BindDropdown(context, "ai_translate.provider",
                                     Options({{"deepseek", L"DeepSeek"},
                                              {"openai", L"OpenAI"},
                                              {"ollama", L"Ollama（本机）"},
                                              {"custom", L"自定义"}}),
                                     Dropdown::Options{});
        grid->Add(std::make_shared<Field>(L"服务提供商", provider));

        auto model = BindText(context, "ai_translate.model", TextField::Options{});
        grid->Add(std::make_shared<Field>(L"模型", model));

        auto key = ApiKeyField(context);
        auto keyField = std::make_shared<Field>(L"API Key", key);
        keyField->Add(MakeFadedCaption(L"密钥由本机 DPAPI 保护，界面与快照只回传是否已保存。"));
        grid->Add(keyField);

        auto endpoint = BindText(context, "ai_translate.endpoint", TextField::Options{});
        auto endpointField = std::make_shared<Field>(L"接口地址", endpoint);
        endpointField->Add(MakeFadedCaption(L"填写完整的 Chat Completions POST 地址；远端必须为 HTTPS。"));
        grid->Add(endpointField, true);

        auto jsonMode = BindDropdown(context, "ai_translate.json_mode",
                                     Options({{"auto", L"自动"}, {"force", L"强制 JSON"}, {"off", L"兼容模式"}}),
                                     Dropdown::Options{});
        auto jsonField = std::make_shared<Field>(L"输出格式", jsonMode);
        jsonField->Add(
            MakeFadedCaption(L"自动：本机地址不附带 response_format；兼容模式适合会拒绝 JSON mode 的服务。"));
        grid->Add(jsonField);

        auto languages = LanguageField(context);
        auto languagesField = std::make_shared<Field>(L"目标语言顺序", languages);
        languagesField->Add(MakeFadedCaption(L"逗号分隔的语言代码。下拉默认顺序：en（英语）、fr（法语）、ru（俄语）、de"
                                             L"（德语）、ja（日语）、ko（韩语）。"));
        grid->Add(languagesField, true);

        page.AddSection(Card({header, grid}));
    }

    // 本地后训练模型：目前只给模块说明，不提供下载或推理按钮。
    {
        auto header = std::make_shared<Column>(4.0f);
        header->Add(MakeTitle(L"本地后训练模型"));
        header->Add(MakeFadedCaption(L"后续版本将支持在本机运行的翻译后训练模型，原文无需离开设备。"
                                     L"当前版本仅保留接口与配置边界，尚未安装或执行本地翻译模型；"
                                     L"模型包未来放在用户数据目录的 models/ai-translate/ 中。"));
        auto status =
            MakeRow(L"模块状态", L"规划中：本地模型下载、量化、许可证与 CPU/GPU 后端将在后续设计评审后开放。", nullptr);
        page.AddSection(Card({header, status}));
    }

    return page.Build();
}
} // namespace native_settings
