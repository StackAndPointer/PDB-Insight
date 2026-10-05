#pragma once

#include "PDBViewerGlobals.h"
#include <vector>

void ShowHeaderView(HTREEITEM hItem);
std::vector<SyntaxSpan> BuildSyntaxSpans(const std::wstring& sourceText);
std::vector<SyntaxSpan> BuildSyntaxSpans(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames);
// Build spans with semantic hints supplied by the caller. `knownFunctionNames`
// overrides the text-only "identifier followed by (" heuristic, which
// misclassifies nested type names and control-flow keywords in generated
// headers.
std::vector<SyntaxSpan> BuildSyntaxSpans(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames);
void ApplySyntaxHighlighting(HWND hRichEdit);
void ApplySyntaxHighlighting(HWND hRichEdit, const std::wstring& text);
void ApplySyntaxHighlighting(HWND hRichEdit, const std::wstring& text,
                             const std::vector<SyntaxSpan>& spans);
// Resolve the RichEdit text color for a syntax kind. Both header-view paint
// paths go through this function so the palette is defined once.
COLORREF SyntaxColorForKind(SyntaxKind kind, COLORREF defaultColor = RGB(0, 0, 0));
void SetRichEditRangeColor(HWND hRichEdit, LONG start, LONG end, COLORREF color);
void SetRichEditRangeBold(HWND hRichEdit, LONG start, LONG end);
std::wstring ReadRichEditText(HWND hRichEdit);
void ApplyRichEditCodeFont(HWND hRichEdit);
std::vector<SyntaxSpan> BuildSyntaxSpansForTest(const std::wstring& sourceText);
std::vector<SyntaxSpan> BuildSyntaxSpansForTest(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames);
