#include "HeaderRenderPlan.h"
#include "FontManager.h"
#include "HeaderViewManager.h"
#include "PDBHeaderGenerator.h"
#include <algorithm>
#include <functional>
#include <unordered_set>

namespace {
void FillFontFields(CHARFORMAT2& cf, const HeaderRenderPlan& plan, COLORREF color) {
    cf.dwMask = CFM_COLOR | CFM_BOLD | CFM_FACE | CFM_SIZE;
    cf.dwEffects = plan.fontWeight >= FW_SEMIBOLD ? CFE_BOLD : 0;
    cf.crTextColor = color;
    cf.yHeight = plan.fontHeight;
    lstrcpynW(reinterpret_cast<LPWSTR>(cf.szFaceName), plan.faceName.c_str(),
              ARRAYSIZE(cf.szFaceName));
}

void AddHintName(std::vector<std::wstring>& names,
                 std::unordered_set<std::wstring>& seen,
                 const std::wstring& name) {
    if (name.empty() || !seen.insert(name).second) return;
    names.push_back(name);
}

void AddTypeRefHints(const TypeRef& type,
                     std::vector<std::wstring>& typeNames,
                     std::unordered_set<std::wstring>& seenTypes) {
    if (!type.name.empty()) {
        AddHintName(typeNames, seenTypes, type.name);
        const size_t templatePos = type.name.find(L'<');
        if (templatePos != std::wstring::npos) {
            AddHintName(typeNames, seenTypes, type.name.substr(0, templatePos));
        }
        const size_t scopePos = type.name.rfind(L"::");
        if (scopePos != std::wstring::npos) {
            AddHintName(typeNames, seenTypes, type.name.substr(scopePos + 2));
        }
    }
    if (type.child) AddTypeRefHints(*type.child, typeNames, seenTypes);
    for (const auto& parameter : type.functionParameters) {
        AddTypeRefHints(parameter, typeNames, seenTypes);
    }
}
std::vector<std::wstring> ExpandTokenVariants(const std::wstring& token) {
    std::vector<std::wstring> variants;
    if (token.empty()) return variants;
    variants.push_back(token);
    const size_t templatePos = token.find(L'<');
    if (templatePos != std::wstring::npos && templatePos > 0) {
        variants.push_back(token.substr(0, templatePos));
    }
    const size_t scopePos = token.rfind(L"::");
    if (scopePos != std::wstring::npos && scopePos + 2 < token.size()) {
        variants.push_back(token.substr(scopePos + 2));
    }
    return variants;
}

// Classify every whole-word occurrence of a known name, respecting identifier
// boundaries so "int" inside "pointer" never matches. Longest names win when
// they overlap, which keeps qualified spellings intact.
void MarkTokens(const std::wstring& text, const std::vector<std::wstring>& names,
                SyntaxKind kind, std::vector<SyntaxSpan>& spans) {
    if (text.empty()) return;
    auto isIdent = [](wchar_t c) {
        return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
               (c >= L'0' && c <= L'9') || c == L'_';
    };
    std::vector<std::wstring> ordered;
    for (const auto& name : names) {
        if (name.empty()) continue;
        ordered.push_back(name);
        for (const auto& variant : ExpandTokenVariants(name)) {
            ordered.push_back(variant);
        }
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const std::wstring& lhs, const std::wstring& rhs) {
                  return lhs.size() > rhs.size();
              });
    ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());

    for (const auto& name : ordered) {
        size_t pos = text.find(name);
        while (pos != std::wstring::npos) {
            const size_t end = pos + name.size();
            const bool leftBoundary = pos == 0 || !isIdent(text[pos - 1]);
            const bool rightBoundary = end >= text.size() || !isIdent(text[end]);
            if (leftBoundary && rightBoundary) {
                spans.push_back({ pos, end, kind });
            }
            pos = text.find(name, pos + 1);
        }
    }
}

void AppendLexicalFiller(const std::wstring& sourceText,
                         std::vector<SyntaxSpan>& spans) {
    const std::vector<SyntaxSpan> lexical = BuildSyntaxSpans(sourceText);
    for (const auto& span : lexical) {
        if (span.kind == SyntaxKind::Comment || span.kind == SyntaxKind::Literal ||
            span.kind == SyntaxKind::Keyword) {
            spans.push_back(span);
        }
    }
    std::sort(spans.begin(), spans.end(),
              [](const SyntaxSpan& lhs, const SyntaxSpan& rhs) {
                  if (lhs.begin != rhs.begin) return lhs.begin < rhs.begin;
                  return lhs.end > rhs.end;
              });
}

}  // namespace

HeaderRenderPlan BuildHeaderRenderPlan(const std::wstring& sourceText) {
    return BuildHeaderRenderPlan(sourceText, {}, {});
}

HeaderRenderPlan BuildHeaderRenderPlan(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames) {
    HeaderRenderPlan plan;
    plan.text = sourceText;
    plan.knownTypeNames = knownTypeNames;
    plan.knownFunctionNames = knownFunctionNames;
    plan.spans = BuildSyntaxSpans(sourceText, knownTypeNames, knownFunctionNames);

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

void CollectHeaderSyntaxHints(const ClassInfo& type,
                              const ModuleInfo* module,
                              std::vector<std::wstring>& typeNames,
                              std::vector<std::wstring>& functionNames) {
    std::unordered_set<std::wstring> seenTypes;
    std::unordered_set<std::wstring> seenFunctions;
    for (const auto& existing : typeNames) seenTypes.insert(existing);
    for (const auto& existing : functionNames) seenFunctions.insert(existing);

    AddHintName(typeNames, seenTypes, type.name);
    for (const auto& base : type.baseClasses) {
        AddHintName(typeNames, seenTypes, base.name);
    }
    std::function<void(const ClassInfo&)> visit = [&](const ClassInfo& current) {
        AddHintName(typeNames, seenTypes, current.name);
        for (const auto& nested : current.nestedTypes) visit(nested);
        for (const auto& member : current.members) {
            AddTypeRefHints(member.typeRef, typeNames, seenTypes);
            if (member.anonymousType) visit(*member.anonymousType);
        }
        for (const auto& vfunc : current.virtualFunctions) {
            AddHintName(functionNames, seenFunctions, vfunc.name);
            AddTypeRefHints(vfunc.returnTypeRef, typeNames, seenTypes);
            for (const auto& parameter : vfunc.parameters) {
                AddTypeRefHints(parameter.typeRef, typeNames, seenTypes);
            }
        }
    };
    visit(type);

    // Also teach the view about the enclosing record's direct bases so
    // qualified spellings like GoldenDerived::GoldenBaseA stay classified as
    // types rather than identifiers.
    if (module) {
        auto findBase = [&module](const std::wstring& name) -> const ClassInfo* {
            for (const auto& candidate : module->classes) {
                if (candidate.name == name) return &candidate;
            }
            for (const auto& candidate : module->structs) {
                if (candidate.name == name) return &candidate;
            }
            for (const auto& candidate : module->unions) {
                if (candidate.name == name) return &candidate;
            }
            return nullptr;
        };
        for (const auto& base : type.baseClasses) {
            if (const ClassInfo* baseType = findBase(base.name)) {
                AddHintName(typeNames, seenTypes, baseType->name);
            }
        }
    }
}

void CollectEnumSyntaxHints(const EnumInfo& type,
                            std::vector<std::wstring>& typeNames,
                            std::vector<std::wstring>& functionNames) {
    std::unordered_set<std::wstring> seenTypes;
    for (const auto& existing : typeNames) seenTypes.insert(existing);
    std::unordered_set<std::wstring> seenFunctions;
    for (const auto& existing : functionNames) seenFunctions.insert(existing);
    // The enum name is the only type in the rendered declaration. Value names
    // intentionally stay identifiers: coloring them as types would present
    // enum constants as if they were type names.
    AddHintName(typeNames, seenTypes, type.name);
    if (!type.underlyingType.empty()) {
        AddHintName(typeNames, seenTypes, type.underlyingType);
    }
    (void)seenFunctions;
}

void CollectFunctionSyntaxHints(const FunctionInfo& func,
                                std::vector<std::wstring>& typeNames,
                                std::vector<std::wstring>& functionNames) {
    std::unordered_set<std::wstring> seenTypes;
    for (const auto& existing : typeNames) seenTypes.insert(existing);
    std::unordered_set<std::wstring> seenFunctions;
    for (const auto& existing : functionNames) seenFunctions.insert(existing);

    if (!func.undecoratedName.empty()) {
        AddHintName(functionNames, seenFunctions, func.undecoratedName);
    }
    AddHintName(functionNames, seenFunctions, func.name);
    AddTypeRefHints(func.returnTypeRef, typeNames, seenTypes);
    for (const auto& parameter : func.parameters) {
        AddTypeRefHints(parameter.typeRef, typeNames, seenTypes);
    }
    if (!func.className.empty()) {
        AddHintName(typeNames, seenTypes, func.className);
    }
}

void CollectGlobalSyntaxHints(const GlobalVariableInfo& var,
                              std::vector<std::wstring>& typeNames,
                              std::vector<std::wstring>& functionNames) {
    std::unordered_set<std::wstring> seenTypes;
    for (const auto& existing : typeNames) seenTypes.insert(existing);
    AddTypeRefHints(var.typeRef, typeNames, seenTypes);
    (void)functionNames;
}

std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const ClassInfo& type,
    const ModuleInfo* module) {
    std::vector<std::wstring> typeNames;
    std::vector<std::wstring> functionNames;
    CollectHeaderSyntaxHints(type, module, typeNames, functionNames);
    std::vector<SyntaxSpan> spans;
    // Classify the model-known names first; the lexical pass then fills in
    // keywords, comments, and literals that are not record-derived.
    MarkTokens(sourceText, typeNames, SyntaxKind::Type, spans);
    MarkTokens(sourceText, functionNames, SyntaxKind::Function, spans);
    AppendLexicalFiller(sourceText, spans);
    return spans;
}

std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const EnumInfo& type) {
    std::vector<std::wstring> typeNames{ type.name };
    if (!type.underlyingType.empty()) typeNames.push_back(type.underlyingType);
    std::vector<SyntaxSpan> spans;
    MarkTokens(sourceText, typeNames, SyntaxKind::Type, spans);
    AppendLexicalFiller(sourceText, spans);
    return spans;
}

std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const FunctionInfo& func) {
    std::vector<std::wstring> typeNames;
    std::vector<std::wstring> functionNames;
    CollectFunctionSyntaxHints(func, typeNames, functionNames);
    std::vector<SyntaxSpan> spans;
    MarkTokens(sourceText, typeNames, SyntaxKind::Type, spans);
    MarkTokens(sourceText, functionNames, SyntaxKind::Function, spans);
    AppendLexicalFiller(sourceText, spans);
    return spans;
}

std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const GlobalVariableInfo& var) {
    std::vector<std::wstring> typeNames;
    std::vector<std::wstring> functionNames;
    CollectGlobalSyntaxHints(var, typeNames, functionNames);
    std::vector<SyntaxSpan> spans;
    MarkTokens(sourceText, typeNames, SyntaxKind::Type, spans);
    AppendLexicalFiller(sourceText, spans);
    return spans;
}

HeaderRenderPlan BuildHeaderRenderPlanFromModel(
    const std::wstring& sourceText, const ClassInfo& type,
    const ModuleInfo* module) {
    HeaderRenderPlan plan = BuildHeaderRenderPlan(sourceText);
    plan.spans = BuildModelSyntaxSpans(sourceText, type, module);
    CollectHeaderSyntaxHints(type, module, plan.knownTypeNames,
                             plan.knownFunctionNames);
    return plan;
}

size_t MapRichEditModelOffset(const std::wstring& modelText,
                              size_t modelOffset) {
    // RichEdit character positions use CRLF for line breaks.
    const size_t target = (std::min)(modelOffset, modelText.size());
    size_t controlOffset = 0;
    size_t modelPos = 0;
    while (modelPos < target) {
        if (modelText[modelPos] == L'\r' &&
            modelPos + 1 < modelText.size() &&
            modelText[modelPos + 1] == L'\n') {
            modelPos += 2;
            controlOffset += 2;
            continue;
        }
        if (modelText[modelPos] == L'\n') {
            ++modelPos;
            controlOffset += 2;
            continue;
        }
        ++modelPos;
        ++controlOffset;
    }
    return controlOffset;
}

bool ApplyHeaderRenderPlan(HWND hRichEdit, const HeaderRenderPlan& plan) {
    if (!hRichEdit || plan.text.empty()) return false;
    const std::wstring actualText = ReadRichEditText(hRichEdit);
    if (actualText.empty()) return false;
    const size_t controlLength = actualText.size();
    const bool exactText = actualText == plan.text;

    auto mapOffset = [&](size_t modelOffset) -> size_t {
        if (exactText) return (std::min)(modelOffset, controlLength);

        // Map logical source offsets to the actual RichEdit buffer while
        // treating LF and CRLF as the same line ending. This avoids the old
        // unconditional CRLF subtraction, which shifted every span after the
        // first newline on controls that preserve CRLF.
        const size_t target = (std::min)(modelOffset, plan.text.size());
        size_t modelPos = 0;
        size_t controlPos = 0;
        while (modelPos < target && controlPos < actualText.size()) {
            const bool modelCrLf = plan.text[modelPos] == L'\r' &&
                modelPos + 1 < plan.text.size() && plan.text[modelPos + 1] == L'\n';
            const bool actualCrLf = actualText[controlPos] == L'\r' &&
                controlPos + 1 < actualText.size() && actualText[controlPos + 1] == L'\n';
            if (modelCrLf) modelPos += 2; else ++modelPos;
            if (actualCrLf) controlPos += 2; else ++controlPos;
        }
        return (std::min)(controlPos, controlLength);
    };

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

    struct MappedSpan {
        size_t begin = 0;
        size_t end = 0;
        SyntaxKind kind = SyntaxKind::Identifier;
    };
    std::vector<MappedSpan> mapped;
    std::vector<size_t> boundaries{0, controlLength};
    mapped.reserve(plan.spans.size());
    for (const auto& span : plan.spans) {
        if (span.begin >= span.end || span.end > plan.text.size()) continue;
        const size_t start = mapOffset(span.begin);
        const size_t end = mapOffset(span.end);
        if (start >= end || start >= controlLength) continue;
        const size_t boundedEnd = (std::min)(end, controlLength);
        mapped.push_back({start, boundedEnd, span.kind});
        boundaries.push_back(start);
        boundaries.push_back(boundedEnd);
    }

    std::sort(boundaries.begin(), boundaries.end());
    boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
    auto priority = [](SyntaxKind kind) {
        switch (kind) {
        case SyntaxKind::Comment: return 60;
        case SyntaxKind::Literal: return 50;
        case SyntaxKind::Keyword: return 40;
        case SyntaxKind::Type: return 30;
        case SyntaxKind::Function: return 25;
        case SyntaxKind::QualifiedIdentifier: return 20;
        default: return 0;
        }
    };
    auto colorFor = [&](SyntaxKind kind) {
        switch (kind) {
        case SyntaxKind::Keyword: return RGB(0, 0, 255);
        case SyntaxKind::Type: return RGB(0, 128, 128);
        case SyntaxKind::Function: return RGB(0, 96, 128);
        case SyntaxKind::QualifiedIdentifier: return RGB(38, 127, 153);
        case SyntaxKind::Comment: return RGB(0, 128, 0);
        case SyntaxKind::Literal: return RGB(163, 21, 21);
        default: return plan.defaultColor;
        }
    };
    for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
        const size_t begin = boundaries[i];
        const size_t end = boundaries[i + 1];
        if (begin >= end) continue;
        const MappedSpan* winner = nullptr;
        for (const auto& candidate : mapped) {
            if (candidate.begin <= begin && end <= candidate.end &&
                (!winner || priority(candidate.kind) > priority(winner->kind))) {
                winner = &candidate;
            }
        }
        if (winner) {
            SetRichEditRangeColor(hRichEdit, static_cast<LONG>(begin),
                                  static_cast<LONG>(end), colorFor(winner->kind));
        }
    }

    const LONG textLength = static_cast<LONG>(controlLength);
    previousSelection.cpMin = max(0L, min(previousSelection.cpMin, textLength));
    previousSelection.cpMax = max(previousSelection.cpMin,
                                  min(previousSelection.cpMax, textLength));
    SendMessageW(hRichEdit, EM_EXSETSEL, 0,
                 reinterpret_cast<LPARAM>(&previousSelection));
    SendMessageW(hRichEdit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hRichEdit, nullptr, TRUE);
    return true;
}
