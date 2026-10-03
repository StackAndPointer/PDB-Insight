#pragma once

#include "PDBData.h"
#include <string>
#include <vector>


struct HeaderRenderPlan {
    std::wstring text;
    std::vector<SyntaxSpan> spans;
    std::wstring faceName;
    int fontHeight = 0;
    int fontWeight = FW_NORMAL;
    UINT charSet = DEFAULT_CHARSET;
    COLORREF defaultColor = RGB(0, 0, 0);
};

HeaderRenderPlan BuildHeaderRenderPlan(const std::wstring& sourceText);
bool ApplyHeaderRenderPlan(HWND hRichEdit, const HeaderRenderPlan& plan);

