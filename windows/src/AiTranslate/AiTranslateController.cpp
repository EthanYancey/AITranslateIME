#include "Private.h"
#include "Globals.h"
#include "MetasequoiaIME.h"
#include "Ipc.h"
#include "../Key/SensitiveInputScope.h"
#include "../Config/HostSettings.h"
#include "ai_translate/cloud_contract.h"
#include "../../../engine/contracts/ai_translate_pipe.h"

#include <algorithm>
#include <cwctype>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace
{
constexpr std::size_t kAiMaxSelectionUtf16 = FanyImeAiTranslate::kMaxRequestChunks * 127;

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

bool Utf8ToWide(const std::string &text, std::wstring &out)
{
    out.clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return false;
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                             nullptr, 0);
    if (required <= 0)
        return false;
    out.resize(static_cast<std::size_t>(required));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(),
                               required) == required;
}

std::wstring AsciiToWide(const char *text)
{
    std::wstring out;
    if (!text)
        return out;
    while (*text)
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*text++)));
    return out;
}

HRESULT SafeGetText(ITfRange *range, TfEditCookie ec, WCHAR *buffer, ULONG capacity, ULONG *fetched)
{
    __try
    {
        return range->GetText(ec, 0, buffer, capacity, fetched);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return E_FAIL;
    }
}

bool ReadRangeText(ITfRange *source, TfEditCookie ec, std::wstring &out, std::size_t maxUnits = kAiMaxSelectionUtf16)
{
    out.clear();
    if (!source)
        return false;
    ITfRange *reader = nullptr;
    if (FAILED(source->Clone(&reader)) || !reader)
        return false;
    wchar_t block[256];
    bool ok = true;
    while (out.size() <= maxUnits)
    {
        const ULONG request = static_cast<ULONG>((std::min)(sizeof(block) / sizeof(block[0]), maxUnits + 1 - out.size()));
        ULONG fetched = 0;
        const HRESULT hr = SafeGetText(reader, ec, block, request, &fetched);
        if (FAILED(hr) || fetched == 0)
        {
            ok = SUCCEEDED(hr);
            break;
        }
        if (fetched > request)
        {
            ok = false;
            break;
        }
        out.append(block, fetched);
        if (out.size() > maxUnits)
        {
            ok = false;
            break;
        }
        if (fetched < request)
            break;
    }
    reader->Release();
    return ok;
}

bool MatchesCommitted(const std::wstring &actual, const std::wstring &pending)
{
    if (actual == pending)
        return true;
    // The upstream Chinese/ASCII spacing policy may add one boundary space
    // inside the composition range at commit. Keep that exact document text.
    return actual == L" " + pending || actual == pending + L" " || actual == L" " + pending + L" ";
}

AiTranslate::FlowKey FlowKeyFor(WPARAM key)
{
    switch (key)
    {
    case VK_RETURN:
        return AiTranslate::FlowKey::Enter;
    case VK_UP:
        return AiTranslate::FlowKey::Up;
    case VK_DOWN:
        return AiTranslate::FlowKey::Down;
    case VK_ESCAPE:
        return AiTranslate::FlowKey::Escape;
    default:
        return AiTranslate::FlowKey::Other;
    }
}

bool HasFlowModifiers()
{
    return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 || (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_MENU) & 0x8000) != 0 || (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
}

bool FlowConsumes(AiTranslate::FlowState state, AiTranslate::FlowKey key, bool hasModifiers)
{
    if (hasModifiers || key == AiTranslate::FlowKey::Other)
        return false;
    switch (state)
    {
    case AiTranslate::FlowState::SourceSelected:
        return key == AiTranslate::FlowKey::Enter || key == AiTranslate::FlowKey::Escape;
    case AiTranslate::FlowState::PickerOpen:
    case AiTranslate::FlowState::Applying:
        return key == AiTranslate::FlowKey::Enter || key == AiTranslate::FlowKey::Up ||
               key == AiTranslate::FlowKey::Down || key == AiTranslate::FlowKey::Escape;
    default:
        return false;
    }
}

bool IsContextCurrent(CMetasequoiaIME *service, const AiTranslate::SessionContext &expected, ITfContext *context)
{
    return service && context && expected.client_id == GetPipeClientId() &&
           service->_IsFocusSessionCurrent(expected.focus_token, context) &&
           service->_IsCompositionEpochCurrent(expected.composition_epoch);
}

std::vector<std::wstring> PickerItems(const std::vector<std::string> &languages)
{
    std::vector<std::wstring> items;
    items.reserve(languages.size());
    for (const auto &code : languages)
    {
        const AiTranslate::LanguageInfo *language = AiTranslate::FindLanguage(code);
        std::wstring label = AsciiToWide(language && language->english_name ? language->english_name : code.c_str());
        label += L" (" + AsciiToWide(code.c_str()) + L")";
        items.push_back(std::move(label));
    }
    return items;
}
} // namespace

// Reads the live document selection on the TSF UI thread. The caller already
// established that the stored context and composition epoch are current.
class CAiReadSelectionEditSession final : public CEditSessionBase
{
  public:
    CAiReadSelectionEditSession(CMetasequoiaIME *service, ITfContext *context, uint64_t focusToken,
                                uint64_t compositionEpoch, bool *readable, bool *sensitive, std::wstring *text)
        : CEditSessionBase(service, context), _focusToken(focusToken), _compositionEpoch(compositionEpoch),
          _readable(readable), _sensitive(sensitive), _text(text)
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        *_readable = false;
        *_sensitive = true;
        if (!_pTextService->_IsFocusSessionCurrent(_focusToken, _pContext) ||
            !_pTextService->_IsCompositionEpochCurrent(_compositionEpoch))
            return S_FALSE;
        *_sensitive = SelectionHasSensitiveInputScope(_pContext, ec);
        TF_SELECTION selection = {};
        ULONG fetched = 0;
        if (FAILED(_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched != 1 ||
            !selection.range)
            return S_OK;
        *_readable = ReadRangeText(selection.range, ec, *_text);
        selection.range->Release();
        return S_OK;
    }

  private:
    uint64_t _focusToken;
    uint64_t _compositionEpoch;
    bool *_readable;
    bool *_sensitive;
    std::wstring *_text;
};

class CAiApplyTranslationEditSession final : public CEditSessionBase
{
  public:
    CAiApplyTranslationEditSession(CMetasequoiaIME *service, ITfContext *context,
                                   const AiTranslate::SessionContext &expected, std::wstring source,
                                   std::wstring translation)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source)),
          _translation(std::move(translation))
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!IsContextCurrent(_pTextService, _expected, _pContext) ||
            SelectionHasSensitiveInputScope(_pContext, ec) || _translation.empty())
            return S_FALSE;
        TF_SELECTION selection = {};
        ULONG fetched = 0;
        if (FAILED(_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched != 1 ||
            !selection.range)
            return S_FALSE;
        std::wstring live;
        const bool readable = ReadRangeText(selection.range, ec, live);
        selection.range->Release();
        if (!readable || live != _source)
            return S_FALSE;
        return _pTextService->_WriteTextAtSelection(ec, _pContext, _translation);
    }

  private:
    AiTranslate::SessionContext _expected;
    std::wstring _source;
    std::wstring _translation;
};

class CAiClearSelectionEditSession final : public CEditSessionBase
{
  public:
    CAiClearSelectionEditSession(CMetasequoiaIME *service, ITfContext *context,
                                 const AiTranslate::SessionContext &expected, std::wstring source)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source))
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!IsContextCurrent(_pTextService, _expected, _pContext))
            return S_FALSE;
        TF_SELECTION selection = {};
        ULONG fetched = 0;
        if (FAILED(_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched != 1 ||
            !selection.range)
            return S_FALSE;
        std::wstring live;
        const bool readable = ReadRangeText(selection.range, ec, live);
        if (!readable || live != _source)
        {
            selection.range->Release();
            return S_FALSE;
        }
        const HRESULT hr = selection.range->Collapse(ec, TF_ANCHOR_END);
        if (SUCCEEDED(hr))
            _pContext->SetSelection(ec, 1, &selection);
        selection.range->Release();
        return hr;
    }

  private:
    AiTranslate::SessionContext _expected;
    std::wstring _source;
};

void CMetasequoiaIME::_RememberAiCommitSource(_In_ const CStringRange *text)
{
    _aiPendingCommitText.clear();
    if (!text || text->GetLength() == 0 || _pComposition == nullptr || !SupportsAiTranslation() || _aiFlow.IsActive())
        return;
    const HostSettings::AiTranslationSettings configured = HostSettings::AiTranslation();
    if (!configured.enabled)
    {
        _aiFlow.SetEnabled(false);
        return;
    }
    _aiFlow.SetEnabled(true);
    _aiFlow.SetLanguages(configured.languages);
    _aiPendingCommitText.assign(text->Get(), static_cast<std::size_t>(text->GetLength()));
}

void CMetasequoiaIME::_PromoteAiTranslateSelection(TfEditCookie ec, _In_ ITfContext *pContext,
                                                   _In_opt_ ITfRange *committedRange, const std::wstring &pending)
{
    _aiPendingCommitText.clear();
    if (!committedRange || pending.empty() || !SupportsAiTranslation() || !pContext)
    {
        if (committedRange)
            committedRange->Release();
        return;
    }
    std::wstring actual;
    const bool sensitive = SelectionHasSensitiveInputScope(pContext, ec);
    if (sensitive || !ReadRangeText(committedRange, ec, actual) || !MatchesCommitted(actual, pending))
    {
        committedRange->Release();
        return;
    }
    TF_SELECTION selection = {};
    selection.range = committedRange;
    selection.style.ase = TF_AE_NONE;
    selection.style.fInterimChar = FALSE;
    const HRESULT selected = pContext->SetSelection(ec, 1, &selection);
    committedRange->Release();
    if (FAILED(selected))
        return;
    std::string sourceUtf8;
    if (!WideToUtf8(actual, sourceUtf8))
        return;
    AiTranslate::SessionContext context;
    context.client_id = GetPipeClientId();
    context.activation_epoch = _CaptureFocusSessionToken();
    context.focus_token = context.activation_epoch;
    context.composition_epoch = _CaptureCompositionEpoch();
    const AiTranslate::FlowDecision decision = _aiFlow.OnCommit(context, sourceUtf8, false);
    if (decision.action != AiTranslate::FlowAction::CaptureSelection)
        return;
    _ReleaseAiTranslateContext();
    _aiSelectedContext = pContext;
    _aiSelectedContext->AddRef();
    _aiSelectionContext = context;
    _aiSourceWide = std::move(actual);
}

void CMetasequoiaIME::_ReleaseAiTranslateContext()
{
    if (_aiSelectedContext)
    {
        _aiSelectedContext->Release();
        _aiSelectedContext = nullptr;
    }
    _aiSelectionContext = {};
    _aiSourceWide.clear();
}

void CMetasequoiaIME::_CancelAiTranslateSelection(bool clearDocumentSelection)
{
    ITfContext *context = _aiSelectedContext;
    _aiSelectedContext = nullptr;
    const auto expected = _aiSelectionContext;
    const std::wstring source = _aiSourceWide;
    _aiSelectionContext = {};
    _aiSourceWide.clear();
    _aiPicker.Hide();
    if (!context)
        return;
    if (clearDocumentSelection && !source.empty())
    {
        auto *session = new (std::nothrow) CAiClearSelectionEditSession(this, context, expected, source);
        if (session)
        {
            HRESULT result = E_FAIL;
            context->RequestEditSession(_tfClientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &result);
            session->Release();
        }
    }
    context->Release();
}

bool CMetasequoiaIME::_AiTranslateOnTestKeyDown(WPARAM wParam, LPARAM lParam)
{
    if (!_aiFlow.IsActive())
        return false;
    const AiTranslate::FlowKey key = FlowKeyFor(wParam);
    const bool modifiers = HasFlowModifiers();
    if (FlowConsumes(_aiFlow.State(), key, modifiers))
    {
        // Holding Enter after opening the picker must not confirm the default
        // language by key repeat.
        if (key == AiTranslate::FlowKey::Enter && (lParam & (1LL << 30)) != 0 &&
            _aiFlow.State() != AiTranslate::FlowState::SourceSelected)
            return true;
        return true;
    }
    // A different key or a chord ends the ownership of the old selection and
    // belongs to the host. Its own edit will replace/move the selected text.
    (void)_aiFlow.OnKey(key, modifiers);
    _CancelAiTranslateSelection(false);
    return false;
}

void CMetasequoiaIME::_StartAiTranslateRequest(uint64_t generation)
{
    _aiPickerStatus = L"正在请求译文…";
    _aiPickerError = false;
    _aiPicker.Update(_aiFlow.HighlightedIndex().value_or(0), _aiPickerStatus, false);
    if (_aiSourceWide.empty() || !SendAiTranslateRequest(generation, _aiSourceWide))
    {
        std::string reason;
        WideToUtf8(L"无法连接翻译服务，请确认输入法后台正在运行", reason);
        (void)_aiFlow.OnTranslationFailed(generation, reason);
        _aiPickerStatus = L"无法连接翻译服务，请确认输入法后台正在运行";
        _aiPickerError = true;
        _aiPicker.Update(_aiFlow.HighlightedIndex().value_or(0), _aiPickerStatus, true);
    }
}

void CMetasequoiaIME::_RequestAiTranslateApply(const std::string &translationUtf8)
{
    std::wstring translation;
    ITfContext *context = _aiSelectedContext;
    const auto expected = _aiSelectionContext;
    const std::wstring source = _aiSourceWide;
    if (!context || source.empty() || !Utf8ToWide(translationUtf8, translation) || translation.empty())
    {
        _CancelAiTranslateSelection(false);
        return;
    }
    auto *session = new (std::nothrow)
        CAiApplyTranslationEditSession(this, context, expected, source, std::move(translation));
    if (session)
    {
        HRESULT result = E_FAIL;
        context->RequestEditSession(_tfClientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &result);
        session->Release();
    }
    _aiPicker.Hide();
    _ReleaseAiTranslateContext();
}

bool CMetasequoiaIME::_AiTranslateOnKeyDown(WPARAM wParam, LPARAM lParam)
{
    if (!_aiFlow.IsActive())
        return false;
    const AiTranslate::FlowKey key = FlowKeyFor(wParam);
    if ((lParam & (1LL << 30)) != 0 && key == AiTranslate::FlowKey::Enter &&
        _aiFlow.State() != AiTranslate::FlowState::SourceSelected)
        return true;
    const AiTranslate::FlowDecision decision = _aiFlow.OnKey(key, HasFlowModifiers());
    switch (decision.action)
    {
    case AiTranslate::FlowAction::ShowPicker:
        _aiPickerStatus = L"正在请求全部目标语言译文…";
        _aiPickerError = false;
        _aiPicker.Show(Global::dllInstanceHandle, PickerItems(_aiFlow.Languages()), decision.highlighted.value_or(0),
                       _aiPickerStatus, false);
        _StartAiTranslateRequest(decision.generation.value_or(_aiFlow.Generation()));
        break;
    case AiTranslate::FlowAction::MoveHighlight:
        _aiPicker.Update(decision.highlighted.value_or(0), _aiPickerStatus, _aiPickerError);
        break;
    case AiTranslate::FlowAction::ApplyTranslation:
        _RequestAiTranslateApply(decision.text);
        break;
    case AiTranslate::FlowAction::RequestTranslation:
        _StartAiTranslateRequest(decision.generation.value_or(_aiFlow.Generation()));
        break;
    case AiTranslate::FlowAction::CancelSelection:
        _CancelAiTranslateSelection(true);
        break;
    case AiTranslate::FlowAction::Consume:
        _aiPickerStatus = _aiFlow.State() == AiTranslate::FlowState::Applying ? L"正在等待译文…" : _aiPickerStatus;
        _aiPicker.Update(_aiFlow.HighlightedIndex().value_or(0), _aiPickerStatus, _aiPickerError);
        break;
    default:
        break;
    }
    return true;
}

void CMetasequoiaIME::_HandleAiTranslationPayload(uint64_t requestId, const std::wstring &payload)
{
    if (!_aiFlow.IsActive() || requestId != _aiFlow.Generation())
        return;
    const auto decoded = FanyImeAiTranslate::DecodePayload(payload);
    if (!decoded.valid)
        return;
    if (!decoded.success)
    {
        std::string reason;
        WideToUtf8(decoded.error.empty() ? L"翻译失败" : decoded.error, reason);
        const auto decision = _aiFlow.OnTranslationFailed(requestId, reason);
        if (decision.action == AiTranslate::FlowAction::StaleDiscarded)
            return;
        _aiPickerStatus = decoded.error.empty() ? L"翻译失败" : decoded.error;
        _aiPickerError = true;
        if (_aiPicker.Visible())
            _aiPicker.Update(_aiFlow.HighlightedIndex().value_or(0), _aiPickerStatus, true);
        return;
    }

    bool readable = false;
    bool sensitive = true;
    std::wstring liveWide;
    if (!IsContextCurrent(this, _aiSelectionContext, _aiSelectedContext))
    {
        _InvalidateAiTranslate();
        return;
    }
    auto *read = new (std::nothrow)
        CAiReadSelectionEditSession(this, _aiSelectedContext, _aiSelectionContext.focus_token,
                                    _aiSelectionContext.composition_epoch, &readable, &sensitive, &liveWide);
    if (!read)
    {
        _InvalidateAiTranslate();
        return;
    }
    HRESULT result = E_FAIL;
    const HRESULT requested =
        _aiSelectedContext->RequestEditSession(_tfClientId, read, TF_ES_SYNC | TF_ES_READ, &result);
    read->Release();
    std::string liveUtf8;
    if (FAILED(requested) || FAILED(result) || !readable || sensitive || !WideToUtf8(liveWide, liveUtf8) ||
        liveWide != _aiSourceWide)
    {
        _InvalidateAiTranslate();
        return;
    }
    std::map<std::string, std::string> translations;
    for (const auto &entry : decoded.translations)
    {
        std::string value;
        if (!WideToUtf8(entry.second, value))
        {
            _InvalidateAiTranslate();
            return;
        }
        translations.emplace(entry.first, std::move(value));
    }
    const AiTranslate::FlowDecision decision =
        _aiFlow.OnTranslationsReady(requestId, _aiSelectionContext, liveUtf8, false, translations);
    if (decision.action == AiTranslate::FlowAction::TranslationsReady)
    {
        _aiPickerStatus = L"译文已就绪，Enter 替换原文";
        _aiPickerError = false;
        _aiPicker.Update(decision.highlighted.value_or(0), _aiPickerStatus, false);
    }
    else if (decision.action == AiTranslate::FlowAction::ApplyTranslation)
    {
        _RequestAiTranslateApply(decision.text);
    }
    else if (decision.action == AiTranslate::FlowAction::StaleDiscarded)
    {
        _InvalidateAiTranslate();
    }
}

void CMetasequoiaIME::_ReconcileAiTranslateSelection(_In_ ITfContext *pContext, TfEditCookie ecReadOnly)
{
    if (!_aiFlow.IsActive())
        return;
    if (!IsContextCurrent(this, _aiSelectionContext, _aiSelectedContext) || pContext != _aiSelectedContext ||
        SelectionHasSensitiveInputScope(pContext, ecReadOnly))
    {
        _InvalidateAiTranslate();
        return;
    }
    TF_SELECTION selection = {};
    ULONG fetched = 0;
    if (FAILED(pContext->GetSelection(ecReadOnly, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched != 1 ||
        !selection.range)
    {
        _InvalidateAiTranslate();
        return;
    }
    std::wstring live;
    const bool readable = ReadRangeText(selection.range, ecReadOnly, live);
    selection.range->Release();
    std::string liveUtf8;
    if (!readable || live != _aiSourceWide || !WideToUtf8(live, liveUtf8) || liveUtf8 != _aiFlow.Source())
        _InvalidateAiTranslate();
}

void CMetasequoiaIME::_InvalidateAiTranslate()
{
    (void)_aiFlow.Invalidate();
    _aiPicker.Hide();
    _ReleaseAiTranslateContext();
}
