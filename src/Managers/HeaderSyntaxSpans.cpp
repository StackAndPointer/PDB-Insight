#include "HeaderViewManager.h"
#include "FontManager.h"
#include "SyntaxToken.h"
#include <algorithm>

std::vector<SyntaxSpan> BuildSyntaxSpans(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames) {
    return Syntax::Analyze(sourceText, knownTypeNames, knownFunctionNames);
}

std::vector<SyntaxSpan> BuildSyntaxSpansForTest(const std::wstring& sourceText) {
    return Syntax::Analyze(sourceText, {}, {});
}

std::vector<SyntaxSpan> BuildSyntaxSpansForTest(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames) {
    return Syntax::Analyze(sourceText, knownTypeNames, knownFunctionNames);
}

std::vector<SyntaxSpan> BuildSyntaxSpans(const std::wstring& sourceText) {
    std::vector<std::wstring> knownTypeNames;
    std::vector<std::wstring> knownFunctionNames;
    if (g_pdbLoaded) {
        auto addType = [&knownTypeNames](const std::wstring& name) {
            if (!name.empty()) knownTypeNames.push_back(name);
        };
        for (const auto& cls : g_moduleInfo.classes) addType(cls.name);
        for (const auto& str : g_moduleInfo.structs) addType(str.name);
        for (const auto& uni : g_moduleInfo.unions) addType(uni.name);
        for (const auto& enm : g_moduleInfo.enums) addType(enm.name);
        for (const auto& func : g_moduleInfo.functions) {
            knownFunctionNames.push_back(func.name);
            if (!func.undecoratedName.empty()) {
                knownFunctionNames.push_back(func.undecoratedName);
            }
        }
        for (const auto& cls : g_moduleInfo.classes) {
            for (const auto& vfunc : cls.virtualFunctions) {
                knownFunctionNames.push_back(vfunc.name);
            }
        }
    }
    return Syntax::Analyze(sourceText, knownTypeNames, knownFunctionNames);
}

std::wstring ReadRichEditText(HWND hRichEdit) {
    GETTEXTLENGTHEX lengthQuery{};
    lengthQuery.flags = GTL_NUMCHARS;
    lengthQuery.codepage = 1200;
    const LONG length = static_cast<LONG>(SendMessageW(
        hRichEdit, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&lengthQuery), 0));
    if (length <= 0) return std::wstring();

    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GETTEXTEX getText{};
    getText.cb = static_cast<DWORD>((text.size()) * sizeof(WCHAR));
    getText.flags = GT_DEFAULT;
    getText.codepage = 1200;
    const LONG copied = static_cast<LONG>(SendMessageW(
        hRichEdit, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&getText), reinterpret_cast<LPARAM>(text.data())));
    if (copied <= 0) return std::wstring();
    text.resize(static_cast<size_t>(copied));
    return text;
}

void ApplyRichEditCodeFont(HWND hRichEdit) {
    HFONT font = FontManager::GetCodeFont();
    if (font) SendMessageW(hRichEdit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void FillCodeFaceAndSize(CHARFORMAT2& cf) {
    HFONT font = FontManager::GetCodeFont();
    if (!font) return;
    LOGFONTW lf{};
    if (GetObjectW(font, sizeof(lf), &lf) <= 0) return;
    lstrcpynW(reinterpret_cast<LPWSTR>(cf.szFaceName), lf.lfFaceName,
              ARRAYSIZE(cf.szFaceName));
    cf.yHeight = static_cast<LONG>(MulDiv(-lf.lfHeight, 72 * 20, FontManager::GetDPI()));
}

void SetRichEditRangeColor(HWND hRichEdit, LONG start, LONG end, COLORREF color) {
    CHARFORMAT2 cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
    cf.crTextColor = color;
    FillCodeFaceAndSize(cf);
    CHARRANGE range{start, end};
    SendMessageW(hRichEdit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
    SendMessageW(hRichEdit, EM_SETCHARFORMAT, SCF_SELECTION,
                 reinterpret_cast<LPARAM>(&cf));
}

void ApplySyntaxHighlighting(HWND hRichEdit, const std::wstring& text,
                             const std::vector<SyntaxSpan>& spans) {
    if (!hRichEdit || text.empty()) return;

    const std::wstring actualText = ReadRichEditText(hRichEdit);
    if (actualText.empty()) return;
    const bool textMatchesControl = actualText == text;
    const std::vector<SyntaxSpan> actualSpans = textMatchesControl
        ? spans : BuildSyntaxSpans(actualText);

    ApplyRichEditCodeFont(hRichEdit);

    const COLORREF COLOR_DEFAULT = RGB(0, 0, 0);
    CHARRANGE previousSelection{};
    SendMessageW(hRichEdit, EM_EXGETSEL, 0,
                 reinterpret_cast<LPARAM>(&previousSelection));

    SendMessageW(hRichEdit, WM_SETREDRAW, FALSE, 0);
    CHARFORMAT2 cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_BOLD | CFM_FACE | CFM_SIZE;
    cf.dwEffects = 0;
    cf.crTextColor = COLOR_DEFAULT;
    FillCodeFaceAndSize(cf);
    SendMessageW(hRichEdit, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));

    for (const auto& span : actualSpans) {
        if (span.begin >= span.end || span.end > actualText.size()) continue;
        const COLORREF color = SyntaxColorForKind(span.kind, COLOR_DEFAULT);
        SetRichEditRangeColor(hRichEdit, static_cast<LONG>(span.begin),
                              static_cast<LONG>(span.end), color);
    }

    const LONG textLength = static_cast<LONG>(actualText.size());
    previousSelection.cpMin = max(0L, min(previousSelection.cpMin, textLength));
    previousSelection.cpMax = max(previousSelection.cpMin, min(previousSelection.cpMax, textLength));
    SendMessageW(hRichEdit, EM_EXSETSEL, 0,
                 reinterpret_cast<LPARAM>(&previousSelection));
    SendMessageW(hRichEdit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hRichEdit, nullptr, TRUE);
}

COLORREF SyntaxColorForKind(SyntaxKind kind, COLORREF defaultColor) {
    switch (kind) {
    case SyntaxKind::Keyword: return RGB(0, 0, 255);
    case SyntaxKind::Type: return RGB(43, 145, 175);
    case SyntaxKind::Function: return RGB(121, 94, 38);
    case SyntaxKind::QualifiedIdentifier: return RGB(38, 127, 153);
    case SyntaxKind::Comment: return RGB(0, 128, 0);
    case SyntaxKind::Literal: return RGB(163, 21, 21);
    default: return defaultColor;
    }
}
