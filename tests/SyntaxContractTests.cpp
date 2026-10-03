#include "HeaderViewManager.h"
#include <iostream>
#include <string>

std::vector<SyntaxSpan> BuildSyntaxSpansForTest(const std::wstring& sourceText);

int main() {
    const std::wstring source =
        L"enum Sexy__Graphics___unnamed_tag_ : int\r\n"
        L"{\r\n"
        L"    DRAWMODE_NORMAL = 0x0,\r\n"
        L"    DRAWMODE_ADDITIVE = 0x1\r\n"
        L"};\r\n"
        L"struct TemplateHolder\r\n"
        L"{\r\n"
        L"    const std::vector<RenderItem> items;\r\n"
        L"};\r\n"
        L"class CallingConventionContract\r\n"
        L"{\r\n"
        L"public:\r\n"
        L"    void __thiscall update(RenderItem *item);\r\n"
        L"};\r\n";
    const auto spans = BuildSyntaxSpansForTest(source);
    if (spans.empty()) {
        std::wcerr << L"No syntax spans were produced.\n";
        return 1;
    }

    auto containsText = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : spans) {
            if (span.kind != kind || span.end > source.size()) continue;
            if (source.substr(span.begin, span.end - span.begin) == text) return true;
        }
        return false;
    };

    if (containsText(L"0x0", SyntaxKind::Identifier) ||
        containsText(L"0x1", SyntaxKind::Identifier)) {
        std::wcerr << L"Numeric enum values were classified as identifiers.\n";
        return 2;
    }
    if (!containsText(L"const", SyntaxKind::Keyword) ||
        !containsText(L"__thiscall", SyntaxKind::Keyword)) {
        std::wcerr << L"const/thiscall keyword highlighting regressed.\n";
        return 3;
    }
    if (!containsText(L"update", SyntaxKind::Function)) {
        std::wcerr << L"Function highlighting regressed for thiscall methods.\n";
        return 4;
    }
    if (!containsText(L"std::vector", SyntaxKind::QualifiedIdentifier) &&
        !containsText(L"std", SyntaxKind::QualifiedIdentifier) &&
        !containsText(L"vector", SyntaxKind::QualifiedIdentifier)) {
        std::wcerr << L"Qualified identifier highlighting regressed for template types.\n";
        return 5;
    }
    std::wcout << L"Syntax contract checks passed.\n";
    return 0;
}

