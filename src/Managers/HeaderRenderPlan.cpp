#include "HeaderRenderPlan.h"
#include "FontManager.h"
#include "HeaderViewManager.h"
#include "PDBHeaderGenerator.h"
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
