#include "Private.h"
#include "Globals.h"
#include "MetasequoiaIME.h"
#include "Ipc.h"
#include "../Key/SensitiveInputScope.h"
#include "../Config/HostSettings.h"
#include "../Composition/CompositionProcessorEngine.h"
#include "../Global/FanyDefines.h"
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
    const int required =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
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
        const ULONG request =
            static_cast<ULONG>((std::min)(sizeof(block) / sizeof(block[0]), maxUnits + 1 - out.size()));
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

bool IsOriginalRange(ITfRange *selection, ITfRange *original, TfEditCookie ec)
{
    if (!selection || !original)
        return false;
    LONG startComparison = 1;
    LONG endComparison = 1;
    return SUCCEEDED(selection->CompareStart(ec, original, TF_ANCHOR_START, &startComparison)) &&
           SUCCEEDED(selection->CompareEnd(ec, original, TF_ANCHOR_END, &endComparison)) && startComparison == 0 &&
           endComparison == 0;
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

bool IsContextCurrent(const CMetasequoiaIME *service, const AiTranslate::SessionContext &expected, ITfContext *context)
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

std::vector<std::wstring> PickerTranslations(
    const std::vector<std::string> &languages,
    const std::vector<std::pair<std::string, FanyImeAiTranslate::WireString>> &translations)
{
    std::vector<std::wstring> rows(languages.size());
    for (std::size_t i = 0; i < languages.size(); ++i)
    {
        for (const auto &entry : translations)
        {
            if (entry.first == languages[i])
            {
                rows[i] = entry.second;
                break;
            }
        }
    }
    return rows;
}
} // namespace

// Reads the live document selection on the TSF UI thread. The caller already
// established that the stored context and composition epoch are current.
class CAiReadSelectionEditSession final : public CEditSessionBase
{
  public:
    CAiReadSelectionEditSession(CMetasequoiaIME *service, ITfContext *context, ITfRange *original, uint64_t focusToken,
                                uint64_t compositionEpoch, bool *readable, bool *sensitive, std::wstring *text)
        : CEditSessionBase(service, context), _focusToken(focusToken), _compositionEpoch(compositionEpoch),
          _original(original), _readable(readable), _sensitive(sensitive), _text(text)
    {
        if (_original)
            _original->AddRef();
    }

    ~CAiReadSelectionEditSession() override
    {
        if (_original)
            _original->Release();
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
        *_readable = ReadRangeText(selection.range, ec, *_text) && IsOriginalRange(selection.range, _original, ec);
        selection.range->Release();
        return S_OK;
    }

  private:
    uint64_t _focusToken;
    uint64_t _compositionEpoch;
    ITfRange *_original;
    bool *_readable;
    bool *_sensitive;
    std::wstring *_text;
};

class CAiApplyTranslationEditSession final : public CEditSessionBase
{
  public:
    CAiApplyTranslationEditSession(CMetasequoiaIME *service, ITfContext *context,
                                   const AiTranslate::SessionContext &expected, ITfRange *original, std::wstring source,
                                   std::wstring translation)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source)),
          _translation(std::move(translation)), _original(original)
    {
        if (_original)
            _original->AddRef();
    }

    ~CAiApplyTranslationEditSession() override
    {
        if (_original)
            _original->Release();
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!IsContextCurrent(_pTextService, _expected, _pContext) || SelectionHasSensitiveInputScope(_pContext, ec) ||
            _translation.empty())
            return S_FALSE;
        TF_SELECTION selection = {};
        ULONG fetched = 0;
        if (FAILED(_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) || fetched != 1 ||
            !selection.range)
            return S_FALSE;
        std::wstring live;
        const bool readable =
            ReadRangeText(selection.range, ec, live) && IsOriginalRange(selection.range, _original, ec);
        selection.range->Release();
        if (!readable || live != _source)
            return S_FALSE;
        return _pTextService->_WriteTextAtSelection(ec, _pContext, _translation);
    }

  private:
    AiTranslate::SessionContext _expected;
    std::wstring _source;
    std::wstring _translation;
    ITfRange *_original;
};

class CAiClearSelectionEditSession final : public CEditSessionBase
{
  public:
    CAiClearSelectionEditSession(CMetasequoiaIME *service, ITfContext *context,
                                 const AiTranslate::SessionContext &expected, ITfRange *original, std::wstring source)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source)), _original(original)
    {
        if (_original)
            _original->AddRef();
    }

    ~CAiClearSelectionEditSession() override
    {
        if (_original)
            _original->Release();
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
        const bool readable =
            ReadRangeText(selection.range, ec, live) && IsOriginalRange(selection.range, _original, ec);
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
    ITfRange *_original;
};

class CAiDraftCommitEditSession final : public CEditSessionBase
{
  public:
    CAiDraftCommitEditSession(CMetasequoiaIME *service, ITfContext *context,
                              const AiTranslate::SessionContext &expected, std::wstring source,
                              std::wstring translation)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source)),
          _translation(std::move(translation))
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!_pTextService->_IsAiDraftCompositionCurrent(&_source) || _translation.empty())
            return S_FALSE;
        CStringRange text;
        text.Set(_translation.c_str(), _translation.size());
        HRESULT hr = _pTextService->_AddCharAndFinalize(ec, _pContext, &text);
        if (FAILED(hr))
            return hr;
        return _pTextService->_HandleCompleteCommitFirst(ec, _pContext);
    }

  private:
    AiTranslate::SessionContext _expected;
    std::wstring _source;
    std::wstring _translation;
};

class CAiDraftCancelEditSession final : public CEditSessionBase
{
  public:
    CAiDraftCancelEditSession(CMetasequoiaIME *service, ITfContext *context,
                              const AiTranslate::SessionContext &expected, std::wstring source)
        : CEditSessionBase(service, context), _expected(expected), _source(std::move(source))
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!_pTextService->_IsAiDraftCompositionCurrent(&_source))
            return S_FALSE;
        return _pTextService->_HandleCancel(ec, _pContext);
    }

  private:
    AiTranslate::SessionContext _expected;
    std::wstring _source;
};

class CAiDraftEraseEditSession final : public CEditSessionBase
{
  public:
    CAiDraftEraseEditSession(CMetasequoiaIME *service, ITfContext *context) : CEditSessionBase(service, context)
    {
    }

    STDMETHODIMP DoEditSession(TfEditCookie ec) override
    {
        const auto scope = _pTextService->_EnterEditSession();
        if (!_pTextService->_IsAiDraftCompositionCurrent())
            return S_FALSE;
        const HRESULT hr = _pTextService->_HandleAiDraftBackspace(ec, _pContext);
        _pTextService->_AiDraftTrace(L"erase edit session hr=" + std::to_wstring(static_cast<long>(hr)) + L" word=" +
                                     GlobalIme::word_for_creating_word);
        return hr;
    }
};

bool CMetasequoiaIME::_IsAiDraftCompositionCurrent(const std::wstring *source) const
{
    if (!SupportsAiTranslationDraft() || !_pCompositionProcessorEngine || !_pContext ||
        _pCompositionProcessorEngine->GetVirtualKeyLength() != 0 || GlobalIme::word_for_creating_word.empty())
        return false;
    if (source && GlobalIme::word_for_creating_word != *source)
        return false;
    if (_aiSelectionContext.client_id != 0 &&
        (!IsContextCurrent(this, _aiSelectionContext, _pContext) || !_aiDraftMode))
        return false;
    return true;
}

bool CMetasequoiaIME::_IsAiDraftEditable() const
{
    return SupportsAiTranslationDraftEdit() && HostSettings::AiTranslation().enabled && _IsAiDraftCompositionCurrent();
}

void CMetasequoiaIME::_AiDraftTrace(const std::wstring &message) const
{
    wchar_t path[1024] = {};
    const DWORD length = GetEnvironmentVariableW(L"AITRANSLATE_DRAFT_TRACE", path, 1024);
    if (length == 0 || length >= 1024)
        return;
    std::string utf8;
    if (!WideToUtf8(message + L"\n", utf8))
        return;
    const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    (void)WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(file);
}

HRESULT CMetasequoiaIME::_HandleAiDraftBackspace(TfEditCookie ec, _In_ ITfContext *pContext)
{
    const std::wstring draft = GlobalIme::word_for_creating_word;
    _AiDraftTrace(L"ai-draft-backspace enter draft=" + draft);
    if (draft.empty())
        return S_OK;
    std::size_t keep = draft.size() - 1;
    if (keep > 0 && draft[keep] >= 0xDC00 && draft[keep] <= 0xDFFF && draft[keep - 1] >= 0xD800 &&
        draft[keep - 1] <= 0xDBFF)
        --keep;
    const std::wstring next = draft.substr(0, keep);
    _AiDraftTrace(L"ai-draft-backspace next=" + next);
    if (next.empty())
    {
        const HRESULT hr = _HandleCancel(ec, pContext);
        (void)SendAiTranslateDraftCommitted();
        return hr;
    }
    FanyImeCreatingWord::Payload payload;
    payload.word = next;
    payload.display_preedit = next;
    const HRESULT hr = _ApplyCreatingWordPayload(ec, pContext, payload);
    _AiDraftTrace(L"ai-draft-backspace payload hr=" + std::to_wstring(static_cast<long>(hr)) + L" word=" +
                  GlobalIme::word_for_creating_word);
    if (SUCCEEDED(hr))
    {
        const bool synced = SendAiTranslateDraftText(next);
        _AiDraftTrace(L"ai-draft-backspace sync sent=" + std::to_wstring(synced) + L" next=" + next);
    }
    return hr;
}

HRESULT CMetasequoiaIME::_HandleAiDraftPunctuation(TfEditCookie ec, _In_ ITfContext *pContext, UINT code, WCHAR wch)
{
    if (!_IsAiDraftEditable())
        return S_FALSE;
    const std::wstring draft = GlobalIme::word_for_creating_word;
    _AiDraftTrace(L"ai-draft-punct enter code=" + std::to_wstring(code) + L" wch=" + std::to_wstring(wch) + L" draft=" +
                  draft);
    std::wstring punctuation;
    if (code == VK_DECIMAL)
    {
        punctuation = L".";
    }
    else if (wch != 0)
    {
        const WCHAR preceding = draft.empty() ? _GetPrecedingCharForSmartPunctuation(ec, pContext) : draft.back();
        _PrepareNestPunctuation(pContext, wch, &ec, {});
        punctuation = _ResolveSmartPunctuation(wch, preceding);
        if (punctuation.empty())
            punctuation.assign(1, wch);
    }
    if (punctuation.empty() || draft.size() + punctuation.size() > 80)
        return S_OK;
    const std::wstring next = draft + punctuation;
    FanyImeCreatingWord::Payload payload;
    payload.word = next;
    payload.display_preedit = next;
    const HRESULT hr = _ApplyCreatingWordPayload(ec, pContext, payload);
    _AiDraftTrace(L"ai-draft-punct payload hr=" + std::to_wstring(static_cast<long>(hr)) + L" next=" + next);
    if (SUCCEEDED(hr))
    {
        const bool synced = SendAiTranslateDraftText(next);
        _AiDraftTrace(L"ai-draft-punct sync sent=" + std::to_wstring(synced) + L" next=" + next);
    }
    return hr;
}

bool CMetasequoiaIME::_BeginAiDraftTranslationFlow()
{
    if (_aiFlow.IsActive() || !_IsAiDraftCompositionCurrent())
        return false;
    const HostSettings::AiTranslationSettings configured = HostSettings::AiTranslation();
    if (!configured.enabled)
        return false;
    const std::wstring draft = GlobalIme::word_for_creating_word;
    std::string sourceUtf8;
    if (!WideToUtf8(draft, sourceUtf8))
        return false;
    _aiFlow.SetEnabled(true);
    _aiFlow.SetLanguages(configured.languages);
    AiTranslate::SessionContext context;
    context.client_id = GetPipeClientId();
    context.activation_epoch = _CaptureFocusSessionToken();
    context.focus_token = context.activation_epoch;
    context.composition_epoch = _CaptureCompositionEpoch();
    if (_aiFlow.OnCommit(context, sourceUtf8, false).action != AiTranslate::FlowAction::CaptureSelection)
        return false;
    _aiDraftMode = true;
    _aiSelectionContext = context;
    _aiSourceWide = draft;
    return true;
}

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
    ITfRange *trackedRange = nullptr;
    if (FAILED(committedRange->Clone(&trackedRange)) || !trackedRange)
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
    {
        trackedRange->Release();
        return;
    }
    std::string sourceUtf8;
    if (!WideToUtf8(actual, sourceUtf8))
    {
        trackedRange->Release();
        return;
    }
    AiTranslate::SessionContext context;
    context.client_id = GetPipeClientId();
    context.activation_epoch = _CaptureFocusSessionToken();
    context.focus_token = context.activation_epoch;
    context.composition_epoch = _CaptureCompositionEpoch();
    const AiTranslate::FlowDecision decision = _aiFlow.OnCommit(context, sourceUtf8, false);
    if (decision.action != AiTranslate::FlowAction::CaptureSelection)
    {
        trackedRange->Release();
        return;
    }
    _ReleaseAiTranslateContext();
    _aiSelectedContext = pContext;
    _aiSelectedContext->AddRef();
    _aiOriginalRange = trackedRange;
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
    if (_aiOriginalRange)
    {
        _aiOriginalRange->Release();
        _aiOriginalRange = nullptr;
    }
    _aiSelectionContext = {};
    _aiSourceWide.clear();
    _aiDraftMode = false;
}

void CMetasequoiaIME::_CancelAiTranslateSelection(bool clearDocumentSelection)
{
    ITfContext *context = _aiSelectedContext;
    ITfRange *original = _aiOriginalRange;
    _aiSelectedContext = nullptr;
    _aiOriginalRange = nullptr;
    const auto expected = _aiSelectionContext;
    const std::wstring source = _aiSourceWide;
    _aiSelectionContext = {};
    _aiSourceWide.clear();
    _aiDraftMode = false;
    _aiPicker.Hide();
    if (!context)
    {
        if (original)
            original->Release();
        return;
    }
    if (clearDocumentSelection && !source.empty())
    {
        auto *session = new (std::nothrow) CAiClearSelectionEditSession(this, context, expected, original, source);
        if (session)
        {
            HRESULT result = E_FAIL;
            const HRESULT requested =
                context->RequestEditSession(_tfClientId, session, TF_ES_SYNC | TF_ES_READWRITE, &result);
            if (FAILED(requested) || FAILED(result))
                context->RequestEditSession(_tfClientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &result);
            session->Release();
        }
    }
    if (original)
        original->Release();
    context->Release();
}

bool CMetasequoiaIME::_AiTranslateOnTestKeyDown(WPARAM wParam, LPARAM lParam)
{
    if (!_aiFlow.IsActive())
    {
        const AiTranslate::FlowKey idleKey = FlowKeyFor(wParam);
        if ((idleKey != AiTranslate::FlowKey::Enter && idleKey != AiTranslate::FlowKey::Escape &&
             static_cast<UINT>(wParam) != VK_BACK) ||
            HasFlowModifiers() || !_IsAiDraftCompositionCurrent())
            return false;
        const HostSettings::AiTranslationSettings configured = HostSettings::AiTranslation();
        return configured.enabled && SupportsAiTranslationDraftEdit();
    }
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
    // belongs to the host. Collapse first so typing continues after the source
    // instead of replacing it with the next character.
    (void)_aiFlow.OnKey(key, modifiers);
    _CancelAiTranslateSelection(true);
    return false;
}

void CMetasequoiaIME::_StartAiTranslateRequest(uint64_t generation)
{
    _aiPickerStatus = L"正在请求译文…";
    _aiPickerError = false;
    _aiPicker.SetPending();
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
    if (_aiDraftMode)
    {
        std::string sourceUtf8;
        if (Utf8ToWide(translationUtf8, translation) && !translation.empty() && !_aiSourceWide.empty() &&
            WideToUtf8(_aiSourceWide, sourceUtf8))
        {
            auto *session = new (std::nothrow)
                CAiDraftCommitEditSession(this, _pContext, _aiSelectionContext, _aiSourceWide, std::move(translation));
            if (session)
            {
                HRESULT result = E_FAIL;
                const HRESULT requested = session && SUCCEEDED(_pContext->RequestEditSession(
                                                         _tfClientId, session, TF_ES_SYNC | TF_ES_READWRITE, &result))
                                              ? result
                                              : E_FAIL;
                session->Release();
                if (requested == S_OK)
                {
                    (void)SendAiTranslateDraftCommitted();
                    _aiPicker.Hide();
                    _ReleaseAiTranslateContext();
                    return;
                }
            }
        }
        if (_IsAiDraftCompositionCurrent(&_aiSourceWide) && !_aiSourceWide.empty() &&
            WideToUtf8(_aiSourceWide, sourceUtf8))
        {
            if (_aiFlow.OnCommit(_aiSelectionContext, sourceUtf8, false).action ==
                AiTranslate::FlowAction::CaptureSelection)
                return;
        }
        _aiPicker.Hide();
        _ReleaseAiTranslateContext();
        return;
    }
    ITfContext *context = _aiSelectedContext;
    const auto expected = _aiSelectionContext;
    const std::wstring source = _aiSourceWide;
    const auto restoreSourceSelection = [&]() {
        std::string sourceUtf8;
        if (!context || !_aiOriginalRange || !IsContextCurrent(this, expected, context) ||
            !WideToUtf8(source, sourceUtf8))
            return false;
        bool readable = false;
        bool sensitive = true;
        std::wstring live;
        auto *read =
            new (std::nothrow) CAiReadSelectionEditSession(this, context, _aiOriginalRange, expected.focus_token,
                                                           expected.composition_epoch, &readable, &sensitive, &live);
        if (!read)
            return false;
        HRESULT result = E_FAIL;
        const HRESULT requested = context->RequestEditSession(_tfClientId, read, TF_ES_SYNC | TF_ES_READ, &result);
        read->Release();
        if (FAILED(requested) || FAILED(result) || !readable || sensitive || live != source)
            return false;
        return _aiFlow.OnCommit(expected, sourceUtf8, false).action == AiTranslate::FlowAction::CaptureSelection;
    };
    if (!context || source.empty() || !Utf8ToWide(translationUtf8, translation) || translation.empty())
    {
        if (!restoreSourceSelection())
            _CancelAiTranslateSelection(false);
        return;
    }
    auto *session = new (std::nothrow)
        CAiApplyTranslationEditSession(this, context, expected, _aiOriginalRange, source, std::move(translation));
    bool applied = false;
    if (session)
    {
        HRESULT result = E_FAIL;
        const HRESULT requested =
            context->RequestEditSession(_tfClientId, session, TF_ES_SYNC | TF_ES_READWRITE, &result);
        applied = SUCCEEDED(requested) && result == S_OK;
        session->Release();
    }
    if (!applied && restoreSourceSelection())
        return;
    _aiPicker.Hide();
    _ReleaseAiTranslateContext();
}

bool CMetasequoiaIME::_AiTranslateOnKeyDown(WPARAM wParam, LPARAM lParam)
{
    const auto eraseDraftBackspace = [&]() {
        _backspaceHoldArmed = true;
        auto *session = new (std::nothrow) CAiDraftEraseEditSession(this, _pContext);
        if (session)
        {
            HRESULT result = E_FAIL;
            const HRESULT requested =
                _pContext->RequestEditSession(_tfClientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &result);
            (void)requested;
            session->Release();
        }
        return true;
    };
    if (!_aiFlow.IsActive())
    {
        const AiTranslate::FlowKey idleKey = FlowKeyFor(wParam);
        if ((idleKey != AiTranslate::FlowKey::Enter && idleKey != AiTranslate::FlowKey::Escape &&
             static_cast<UINT>(wParam) != VK_BACK) ||
            HasFlowModifiers() || !_IsAiDraftCompositionCurrent() || !HostSettings::AiTranslation().enabled ||
            !SupportsAiTranslationDraftEdit())
            return false;
        if (static_cast<UINT>(wParam) == VK_BACK)
            return eraseDraftBackspace();
        if ((lParam & (1LL << 30)) != 0)
            return true;
        if (idleKey == AiTranslate::FlowKey::Escape)
        {
            const std::wstring draft = GlobalIme::word_for_creating_word;
            AiTranslate::SessionContext context;
            context.client_id = GetPipeClientId();
            context.activation_epoch = _CaptureFocusSessionToken();
            context.focus_token = context.activation_epoch;
            context.composition_epoch = _CaptureCompositionEpoch();
            auto *session = new (std::nothrow) CAiDraftCancelEditSession(this, _pContext, context, draft);
            bool cancelled = false;
            if (session)
            {
                HRESULT result = E_FAIL;
                const HRESULT requested =
                    _pContext->RequestEditSession(_tfClientId, session, TF_ES_SYNC | TF_ES_READWRITE, &result);
                cancelled = SUCCEEDED(requested) && result == S_OK;
                session->Release();
            }
            if (cancelled)
                (void)SendAiTranslateDraftCommitted();
            return true;
        }
        if (!_BeginAiDraftTranslationFlow())
            return true;
    }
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
        if (static_cast<UINT>(wParam) == VK_BACK && !HasFlowModifiers() && _IsAiDraftEditable())
            return eraseDraftBackspace();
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

    _aiPicker.SetTranslations(PickerTranslations(_aiFlow.Languages(), decoded.translations));

    if (_aiDraftMode)
    {
        if (!_IsAiDraftCompositionCurrent(&_aiSourceWide))
        {
            _InvalidateAiTranslate();
            return;
        }
        std::string liveUtf8;
        if (!WideToUtf8(GlobalIme::word_for_creating_word, liveUtf8))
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
        CAiReadSelectionEditSession(this, _aiSelectedContext, _aiOriginalRange, _aiSelectionContext.focus_token,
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
    if (_aiDraftMode)
    {
        if (!_IsAiDraftCompositionCurrent(&_aiSourceWide))
            _InvalidateAiTranslate();
        return;
    }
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
    const bool readable = ReadRangeText(selection.range, ecReadOnly, live) &&
                          IsOriginalRange(selection.range, _aiOriginalRange, ecReadOnly);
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
