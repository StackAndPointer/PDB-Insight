#include "HeaderRenderPlan.h"
#include "FontManager.h"
#include "HeaderViewManager.h"

namespace {
void FillFontFields(CHARFORMAT2& cf, const HeaderRenderPlan& plan, COLORREF color) {
    cf.dwMask = CFM_COLOR | CFM_BOLD | CFM_FACE | CFM_SIZE;
    cf.dwEffects = plan.fontWeight >= FW_SEMIBOLD ? CFE_BOLD : 0;
    cf.crTextColor = color;
    cf.yHeight = plan.fontHeight;
    lstrcpynW(reinterpret_cast<LPWSTR>(cf.szFaceName), plan.faceName.c_str(),
              ARRAYSIZE(cf.szFaceName));
}
}  // namespace

HeaderRenderPlan BuildHeaderRenderPlan(const std::wstring& sourceText) {
    HeaderRenderPlan plan;
    plan.text = sourceText;
    plan.spans = BuildSyntaxSpans(sourceText);

    HFONT font = FontManager::GetCodeFont();
    if (!font) return plan;

    LOGFONTW logFont{};
    if (GetObjectW(font, sizeof(logFont), &logFont) <= 0) return plan;

    plan.faceName = logFont.lfFaceName;
    plan.fontHeight = static_cast<int>(
        MulDiv(-logFont.lfHeight, 72 * 20, FontManager::GetDPI()));
    plan.fontWeight = logFont.lfWeight;
    plan.charSet = logFont.lfCharSet;
    return plan;
}

bool ApplyHeaderRenderPlan(HWND hRichEdit, const HeaderRenderPlan& plan) {
    if (!hRichEdit || plan.text.empty()) return false;
    const std::wstring actualText = ReadRichEditText(hRichEdit);
    if (actualText != plan.text) return false;

    ApplyRichEditCodeFont(hRichEdit);

    CHARRANGE previousSelection{};
    SendMessageW(hRichEdit, EM_EXGETSEL, 0,
                 reinterpret_cast<LPARAM>(&previousSelection));
    SendMessageW(hRichEdit, WM_SETREDRAW, FALSE, 0);

    CHARFORMAT2 cf{};
    cf.cbSize = sizeof(cf);
    FillFontFields(cf, plan, plan.defaultColor);
    SendMessageW(hRichEdit, EM_SETCHARFORMAT, SCF_ALL,
                 reinterpret_cast<LPARAM>(&cf));

    for (const auto& span : plan.spans) {
        if (span.begin >= span.end || span.end > plan.text.size()) continue;
        COLORREF color = plan.defaultColor;
        switch (span.kind) {
        case SyntaxKind::Keyword: color = RGB(0, 0, 255); break;
        case SyntaxKind::Type: color = RGB(43, 145, 175); break;
        case SyntaxKind::Function: color = RGB(121, 94, 38); break;
        case SyntaxKind::QualifiedIdentifier: color = RGB(38, 127, 153); break;
        case SyntaxKind::Comment: color = RGB(0, 128, 0); break;
        case SyntaxKind::Literal: color = RGB(163, 21, 21); break;
        default: break;
        }
        SetRichEditRangeColor(hRichEdit, static_cast<LONG>(span.begin),
                              static_cast<LONG>(span.end), color);
    }

    const LONG textLength = static_cast<LONG>(plan.text.size());
    // Do not overwrite an active selection. Applying colors moves the internal
    // selection as a side effect; restoring blindly would cancel a drag-select
    // that the user just performed.
    if (previousSelection.cpMin == previousSelection.cpMax) {
        previousSelection.cpMin = max(0L, min(previousSelection.cpMin, textLength));
        previousSelection.cpMax = max(previousSelection.cpMin,
                                      min(previousSelection.cpMax, textLength));
        SendMessageW(hRichEdit, EM_EXSETSEL, 0,
                     reinterpret_cast<LPARAM>(&previousSelection));
    }
    SendMessageW(hRichEdit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hRichEdit, nullptr, TRUE);
    return true;
}
