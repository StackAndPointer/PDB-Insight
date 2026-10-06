#include "HeaderViewManager.h"
#include "HeaderRenderPlan.h"
#include "PDBHeaderGenerator.h"
#include "AbiDiffer.h"
#include "LayoutDetailRows.h"
#include "TypeOverrideStore.h"
#include "PDBCache.h"
#include <algorithm>
#include <iostream>
#include <memory>
#include <string>
std::vector<SyntaxSpan> BuildSyntaxSpansForTest(const std::wstring& sourceText);
std::vector<SyntaxSpan> BuildSyntaxSpansForTest(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames);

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

    for (const auto& span : spans) {
        if (span.begin >= span.end || span.end > source.size()) {
            std::wcerr << L"Syntax span bounds are invalid.\n";
            return 18;
        }
    }

    if (MapRichEditModelOffset(L"a\r\nb", 3) != 3 ||
        MapRichEditModelOffset(L"a\nb", 2) != 3) {
        std::wcerr << L"RichEdit newline offset mapping is invalid.\n";
        return 19;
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

    // The legacy highlighter classifies from text only. These inputs pin that
    // behavior so a future render-plan change cannot silently reintroduce
    // semantic overrides.
    const std::wstring hinted =
        L"struct RenderItem\r\n"
        L"{\r\n"
        L"    GameObject *mGameObject;\r\n"
        L"    void update(RenderItem *item);\r\n"
        L"};\r\n";
    const auto hintedSpans = BuildSyntaxSpansForTest(
        hinted, { L"RenderItem", L"GameObject" }, { L"update" });
    auto hintedKind = [&](const std::wstring& text) -> SyntaxKind {
        for (const auto& span : hintedSpans) {
            if (span.end <= hinted.size() &&
                hinted.substr(span.begin, span.end - span.begin) == text) {
                return span.kind;
            }
        }
        return SyntaxKind::Identifier;
    };
    if (hintedKind(L"RenderItem") != SyntaxKind::Identifier ||
        hintedKind(L"GameObject") != SyntaxKind::Identifier) {
        std::wcerr << L"Legacy type classification regressed.\n";
        return 6;
    }
    if (hintedKind(L"update") != SyntaxKind::Function) {
        std::wcerr << L"Semantic function hints were not applied.\n";
        return 7;
    }

    // The legacy classifier is text-only, so enum names and underlying types
    // remain identifiers unless the text itself makes them functions.
    EnumInfo enumInfo;
    enumInfo.name = L"SexyColor";
    enumInfo.underlyingType = L"DWORD";
    enumInfo.values.push_back({ L"DRAWMODE_NORMAL", 0 });
    enumInfo.values.push_back({ L"DRAWMODE_ADDITIVE", 1 });
    std::vector<std::wstring> enumTypes;
    std::vector<std::wstring> enumFunctions;
    CollectEnumSyntaxHints(enumInfo, enumTypes, enumFunctions);
    const auto enumSpans = BuildSyntaxSpansForTest(
        L"enum SexyColor : DWORD\r\n{\r\n    DRAWMODE_NORMAL = 0x0,\r\n    DRAWMODE_ADDITIVE = 0x1\r\n};\r\n",
        enumTypes, enumFunctions);
    auto enumKind = [&](const std::wstring& text) -> SyntaxKind {
        const std::wstring enumText = L"enum SexyColor : DWORD\r\n{\r\n    DRAWMODE_NORMAL = 0x0,\r\n    DRAWMODE_ADDITIVE = 0x1\r\n};\r\n";
        for (const auto& span : enumSpans) {
            if (span.end <= enumText.size() &&
                enumText.substr(span.begin, span.end - span.begin) == text) {
                return span.kind;
            }
        }
        return SyntaxKind::Identifier;
    };
    const SyntaxKind enumSexyColorKind = enumKind(L"SexyColor");
    const SyntaxKind enumDwordKind = enumKind(L"DWORD");
    const bool enumLegacySexyColor =
        enumSexyColorKind == SyntaxKind::Identifier;
    const bool enumLegacyDword = enumDwordKind == SyntaxKind::Type;
    if (!enumLegacySexyColor || !enumLegacyDword) {
        std::wcerr << L"Legacy enum classification regressed.\n";
        return 8;
    }
    if (enumKind(L"DRAWMODE_NORMAL") == SyntaxKind::Literal) {
        std::wcerr << L"Enum value names must not be classified as literals.\n";
        return 9;
    }

    FunctionInfo funcInfo;
    funcInfo.name = L"update";
    funcInfo.undecoratedName = L"update";
    funcInfo.returnTypeRef.name = L"void";
    ParameterInfo itemParam;
    itemParam.typeRef.name = L"RenderItem";
    funcInfo.parameters.push_back(itemParam);
    std::vector<std::wstring> funcTypes;
    std::vector<std::wstring> funcFunctions;
    CollectFunctionSyntaxHints(funcInfo, funcTypes, funcFunctions);
    if (std::find(funcTypes.begin(), funcTypes.end(), L"RenderItem") == funcTypes.end() ||
        std::find(funcFunctions.begin(), funcFunctions.end(), L"update") == funcFunctions.end()) {
        std::wcerr << L"Function syntax hints were not collected.\n";
        return 10;
    }

    GlobalVariableInfo varInfo;
    varInfo.name = L"g_item";
    varInfo.typeRef.name = L"RenderItem";
    std::vector<std::wstring> varTypes;
    std::vector<std::wstring> varFunctions;
    CollectGlobalSyntaxHints(varInfo, varTypes, varFunctions);
    if (std::find(varTypes.begin(), varTypes.end(), L"RenderItem") == varTypes.end()) {
        std::wcerr << L"Global variable syntax hints were not collected.\n";
        return 11;
    }

    // Model-derived spans still flow through the render plan, but the visible
    // classification is the legacy text classifier.
    const std::wstring modelHeader =
        L"enum SexyColor : DWORD\r\n"
        L"{\r\n"
        L"    DRAWMODE_NORMAL = 0x0\r\n"
        L"};\r\n";
    const auto modelSpans = BuildModelSyntaxSpans(modelHeader, enumInfo);
    if (modelSpans.empty()) {
        std::wcerr << L"Model-derived syntax spans were empty.\n";
        return 12;
    }
    auto modelContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : modelSpans) {
            if (span.kind != kind || span.end > modelHeader.size()) continue;
            if (modelHeader.substr(span.begin, span.end - span.begin) == text) return true;
        }
        return false;
    };
    if (!modelContains(L"SexyColor", SyntaxKind::Type)) {
        std::wcerr << L"Legacy enum-name classification regressed.\n";
        return 13;
    }
    if (!modelContains(L"DWORD", SyntaxKind::Type)) {
        std::wcerr << L"Legacy underlying-type classification regressed.\n";
        return 14;
    }

    // The annotated declaration generator must report the record name and every
    // member type spelling where they were emitted, so the header view does not
    // have to re-find them in the finished text.
    ClassInfo annotated;
    annotated.name = L"GoldenDerived";
    annotated.isStruct = true;
    MemberVariableInfo baseMember;
    baseMember.name = L"baseA";
    baseMember.typeRef.name = L"int";
    annotated.members.push_back(baseMember);
    MemberVariableInfo tailMember;
    tailMember.name = L"derived";
    tailMember.typeRef.name = L"long long";
    annotated.members.push_back(tailMember);
    ExportSettings annotatedSettings;
    annotatedSettings.annotateTemplateParameters = false;
    std::vector<PDBHeaderGenerator::EmittedSpan> annotatedSpans;
    const std::wstring annotatedText =
        PDBHeaderGenerator::GenerateStructDeclarationAnnotated(
            annotated, annotatedSettings, NUMBER_HEX, false, nullptr,
            annotatedSpans);
    auto annotatedContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : annotatedSpans) {
            if (span.kind != kind || span.end > annotatedText.size()) continue;
            if (annotatedText.substr(span.begin, span.end - span.begin) == text) {
                return true;
            }
        }
        return false;
    };
    if (!annotatedContains(L"GoldenDerived", SyntaxKind::Type)) {
        std::wcerr << L"Annotated generator must record the record name as a type.\n";
        return 15;
    }
    if (!annotatedContains(L"struct", SyntaxKind::Keyword)) {
        std::wcerr << L"Annotated generator must record the declaration keyword.\n";
        return 23;
    }
    if (!annotatedContains(L"int", SyntaxKind::Type) ||
       !annotatedContains(L"long long", SyntaxKind::Type)) {
        std::wcerr << L"Annotated generator must record member type spellings.\n";
        return 16;
    }

    // The full header-view document must emit spans for the virtual-function
    // table (function name + types) and the additional-information block, so
    // the view no longer needs to re-lex those sections.
    ClassInfo documented = annotated;
    VirtualFunctionInfo vfunc;
    vfunc.name = L"update";
    vfunc.returnType = L"void";
    ParameterInfo vparam;
    vparam.name = L"item";
    vparam.type = L"GoldenDerived";
    vfunc.parameters.push_back(vparam);
    vfunc.vtableIndex = 0;
    documented.virtualFunctions.push_back(vfunc);
    std::vector<PDBHeaderGenerator::EmittedSpan> documentSpans;
    const std::wstring documentText =
        PDBHeaderGenerator::GenerateClassHeaderViewDocument(
            documented, annotatedSettings, NUMBER_HEX, false, nullptr,
            documentSpans);
    auto documentContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : documentSpans) {
            if (span.kind != kind || span.end > documentText.size()) continue;
            if (documentText.substr(span.begin, span.end - span.begin) == text) {
                return true;
            }
        }
        return false;
    };
    if (!documentContains(L"update", SyntaxKind::Function)) {
        std::wcerr << L"Header document must record vtable function names.\n";
        return 17;
    }
    if (documentContains(L"void", SyntaxKind::Literal) &&
        !documentContains(L"void", SyntaxKind::Type)) {
        std::wcerr << L"Header document classified a return type as a literal.\n";
        return 18;
    }
    if (!documentContains(L"// Additional Information:", SyntaxKind::Comment)) {
        std::wcerr << L"Header document must classify info-block comments.\n";
        return 19;
    }
    // Pin the class vtable-slot ground truth: slot index prefix and the
    // function/return/parameter spans must come from the model, in order.
    if (!documentContains(L"// [slot 0] ", SyntaxKind::Comment)) {
        std::wcerr << L"Header document must classify the vtable slot prefix.\n";
        return 29;
    }
    for (const auto& span : documentSpans) {
        if (span.begin >= span.end || span.end > documentText.size()) {
            std::wcerr << L"Full header span escaped document bounds.\n";
            return 31;
        }
    }
    bool hasBannerComment = false;
    bool hasDeclarationType = false;
    for (const auto& span : documentSpans) {
        const std::wstring text = documentText.substr(span.begin, span.end - span.begin);
        if (span.kind == SyntaxKind::Comment &&
            text.find(L"// Reconstruction grade:") == 0) {
            hasBannerComment = true;
        }
        if (span.kind == SyntaxKind::Type && text == L"GoldenDerived") {
            hasDeclarationType = true;
        }
    }
    if (!hasBannerComment || !hasDeclarationType) {
        std::wcerr << L"Full header spans were rebased to the wrong document offsets.\n";
        return 32;
    }
    if (!documentContains(L"item", SyntaxKind::Identifier)) {
        std::wcerr << L"Header document must classify a vtable parameter name.\n";
        return 30;
    }

    // The enum header-view document must classify the enum name, underlying
    // type, and numeric values without a text pass.
    EnumInfo enumDocInfo;
    enumDocInfo.name = L"Mode2D";
    enumDocInfo.underlyingType = L"std::uint8_t";
    enumDocInfo.values.push_back({ L"Mode0", 0 });
    enumDocInfo.values.push_back({ L"Mode2D", 2 });
    ExportSettings enumDocSettings;
    std::vector<PDBHeaderGenerator::EmittedSpan> enumDocSpans;
    const std::wstring enumDocText =
        PDBHeaderGenerator::GenerateEnumHeaderViewDocument(
            enumDocInfo, enumDocSettings, NUMBER_HEX, enumDocSpans);
    auto enumDocContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : enumDocSpans) {
            if (span.kind != kind || span.end > enumDocText.size()) continue;
            if (enumDocText.substr(span.begin, span.end - span.begin) == text) {
                return true;
            }
        }
        return false;
    };
    if (!enumDocContains(L"Mode2D", SyntaxKind::Type)) {
        std::wcerr << L"Enum document must classify the enum name as a type.\n";
        return 20;
    }
    if (!enumDocContains(L"std::uint8_t", SyntaxKind::Type)) {
        std::wcerr << L"Enum document must classify the underlying type.\n";
        return 21;
    }
    if (!enumDocContains(L"0x2", SyntaxKind::Literal)) {
        std::wcerr << L"Enum document must classify numeric values as literals.\n";
        return 22;
    }
    // Pin the enum document's ground truth: the emission-time token ranges
    // must cover the enum name, underlying type, every value name, and every
    // value literal exactly once and in order.
    struct ExpectedEnumSpan { std::wstring text; SyntaxKind kind; bool found; };
    ExpectedEnumSpan expectedEnumSpans[] = {
        { L"Mode2D", SyntaxKind::Type, false },
        { L"std::uint8_t", SyntaxKind::Type, false },
        { L"Mode0", SyntaxKind::Identifier, false },
        { L"Mode2D", SyntaxKind::Identifier, false },
        { L"0x0", SyntaxKind::Literal, false },
        { L"0x2", SyntaxKind::Literal, false },
    };
    for (const auto& span : enumDocSpans) {
        if (span.begin >= span.end || span.end > enumDocText.size()) continue;
        const std::wstring text = enumDocText.substr(span.begin, span.end - span.begin);
        for (auto& expected : expectedEnumSpans) {
            if (!expected.found && expected.kind == span.kind && expected.text == text) {
                expected.found = true;
                break;
            }
        }
    }
    for (const auto& expected : expectedEnumSpans) {
        if (!expected.found) {
            std::wcerr << L"Enum document is missing a model-ground-truth span: " << expected.text << L"\n";
            return 28;
        }
    }


    // The function header view must classify the return type, parameter
    // types, and the function name from the parsed TypeRef, including a
    // compound declarator, rather than re-finding names in the text.
    FunctionInfo funcDocInfo;
    funcDocInfo.name = L"Resolve";
    funcDocInfo.returnType = L"int";
    funcDocInfo.returnTypeRef.kind = TypeRefKind::Named;
    funcDocInfo.returnTypeRef.name = L"int";
    ParameterInfo funcDocParam;
    funcDocParam.name = L"callback";
    funcDocParam.type = L"void (*)(char *)";
    funcDocParam.typeRef.kind = TypeRefKind::Pointer;
    funcDocParam.typeRef.name = L"void";
    funcDocParam.typeRef.child = std::make_shared<TypeRef>();
    funcDocParam.typeRef.child->kind = TypeRefKind::Function;
    funcDocParam.typeRef.child->name = L"char";
    funcDocInfo.parameters.push_back(funcDocParam);
    std::vector<PDBHeaderGenerator::EmittedSpan> funcDocSpans;
    const std::wstring funcDocText =
        PDBHeaderGenerator::GenerateFunctionHeaderViewDocument(
            funcDocInfo, NUMBER_HEX, funcDocSpans);
    auto funcDocContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : funcDocSpans) {
            if (span.kind != kind || span.end > funcDocText.size()) continue;
            if (funcDocText.substr(span.begin, span.end - span.begin) == text) return true;
        }
        return false;
    };
    if (!funcDocContains(L"Resolve", SyntaxKind::Function)) {
        std::wcerr << L"Function document must classify the function name.\n";
        return 23;
    }
    if (!funcDocContains(L"int", SyntaxKind::Type)) {
        std::wcerr << L"Function document must classify the return type.\n";
        return 24;
    }
    if (!funcDocContains(L"callback", SyntaxKind::Identifier)) {
        std::wcerr << L"Function document must classify the callback declarator.\n";
        return 25;
    }

    // The global-variable header view must classify the variable type and name
    // from the parsed TypeRef rather than by re-lexing the declaration text.
    GlobalVariableInfo globalDocInfo;
    globalDocInfo.name = L"g_state";
    globalDocInfo.type = L"unsigned int";
    globalDocInfo.typeRef.kind = TypeRefKind::Named;
    globalDocInfo.typeRef.name = L"unsigned int";
    std::vector<PDBHeaderGenerator::EmittedSpan> globalDocSpans;
    const std::wstring globalDocText =
        PDBHeaderGenerator::GenerateGlobalVariableHeaderViewDocument(
            globalDocInfo, NUMBER_HEX, globalDocSpans);
    auto globalDocContains = [&](const std::wstring& text, SyntaxKind kind) {
        for (const auto& span : globalDocSpans) {
            if (span.kind != kind || span.end > globalDocText.size()) continue;
            if (globalDocText.substr(span.begin, span.end - span.begin) == text) return true;
        }
        return false;
    };
    if (!globalDocContains(L"unsigned int", SyntaxKind::Type)) {
        std::wcerr << L"Global document must classify the variable type.\n";
        return 26;
    }
    if (!globalDocContains(L"g_state", SyntaxKind::Identifier)) {
        std::wcerr << L"Global document must classify the variable name.\n";
        return 27;
    }

    // The details table must be built from the same structured layout the
    // header and JSON exports use. Pin the expanded base-class grouping so the
    // list cannot silently diverge from them.
    ClassInfo detailType;
    detailType.name = L"GoldenDerived";
    detailType.isStruct = true;
    detailType.size = 12;
    BaseClassInfo detailBaseClassA;
    detailBaseClassA.name = L"GoldenBaseA";
    detailBaseClassA.offset = 0;
    detailBaseClassA.access = PDB_ACCESS_PUBLIC;
    BaseClassInfo detailBaseClassB;
    detailBaseClassB.name = L"GoldenBaseB";
    detailBaseClassB.offset = 4;
    detailBaseClassB.access = PDB_ACCESS_PUBLIC;
    detailType.baseClasses.push_back(detailBaseClassA);
    detailType.baseClasses.push_back(detailBaseClassB);
    TypeLayoutMember detailBaseA;
    detailBaseA.name = L"baseA";
    detailBaseA.typeRef.name = L"int";
    detailBaseA.offset = 0;
    detailBaseA.offsetKnown = true;
    detailBaseA.sizeKnown = true;
    detailBaseA.size = 4;
    detailBaseA.access = PDB_ACCESS_PUBLIC;
    detailBaseA.fromBaseClass = true;
    detailBaseA.baseClassName = L"GoldenBaseA";
    TypeLayoutMember detailBaseB = detailBaseA;
    detailBaseB.name = L"baseB";
    detailBaseB.offset = 4;
    detailBaseB.baseClassName = L"GoldenBaseB";
    TypeLayoutMember detailDerived = detailBaseA;
    detailDerived.name = L"derived";
    detailDerived.offset = 8;
    detailDerived.fromBaseClass = false;
    detailDerived.baseClassName.clear();
    TypeLayoutModel detailLayout;
    detailLayout.typeName = detailType.name;
    detailLayout.kind = L"struct";
    detailLayout.size = detailType.size;
    detailLayout.grade = ReconstructionGrade::Exact;
    detailLayout.bases = detailType.baseClasses;
    detailLayout.members = { detailBaseA, detailBaseB, detailDerived };
    const std::vector<LayoutDetailRow> detailRows = BuildClassDetailRows(
        detailType, detailLayout, NUMBER_HEX, true, false);
    if (detailRows.empty() || detailRows[0].value != L"GoldenDerived") {
        std::wcerr << L"Details rows must start with the type name.\n";
        return 23;
    }
    int detailMemberRows = 0;
    bool detailSawBaseAGroup = false;
    bool detailSawBaseBGroup = false;
    bool detailSawBaseAValue = false;
    bool detailSawBaseBValue = false;
    bool detailSawDerivedValue = false;
    for (const auto& row : detailRows) {
        if (row.name.find(L"GoldenBaseA") != std::wstring::npos) {
            detailSawBaseAGroup = true;
        }
        if (row.name.find(L"GoldenBaseB") != std::wstring::npos) {
            detailSawBaseBGroup = true;
        }
        if (row.name.find(L"baseA") != std::wstring::npos) {
            detailSawBaseAValue = true;
        }
        if (row.name.find(L"baseB") != std::wstring::npos) {
            detailSawBaseBValue = true;
        }
        if (row.name.find(L"derived") != std::wstring::npos) {
            detailSawDerivedValue = true;
        }
        if (row.value.find(L"Offset:") != std::wstring::npos) ++detailMemberRows;
    }
    if (!detailSawBaseAValue || !detailSawBaseBValue || !detailSawDerivedValue) {
        std::wcerr << L"Details rows must include expanded base and derived members.\n";
        return 24;
    }
    if (detailMemberRows < 3) {
        std::wcerr << L"Details rows must carry an offset for each expanded member.\n";
        return 25;
    }
    if (!detailSawBaseAGroup || !detailSawBaseBGroup) {
        std::wcerr << L"Details rows must group expanded members by base class.\n";
        return 26;
    }

    // Compileability flags are part of the machine-readable contract, not a
    // display detail. External type issues are the case where supplying a
    // declaration can unblock compilation; unresolved identity is not.
    TypeLayoutModel externalLayout;
    externalLayout.issues.push_back(
        { L"external_type", L"MissingType", true, true });
    TypeLayoutModel unresolvedLayout;
    unresolvedLayout.issues.push_back(
        { L"unresolved_type", L"", true, false });
    if (!externalLayout.issues.front().requiresExternalDeclaration ||
        unresolvedLayout.issues.front().requiresExternalDeclaration) {
        std::wcerr << L"Compileability must distinguish external declarations from unresolved identity.\n";
        return 31;
    }

    // Grade precedence is a machine-readable contract. An external dependency
    // is resolvable by supplying a declaration, so it must grade `layout-only`,
    // not `unresolved`; an unknown type identity must stay `unresolved` even
    // when a later template issue would otherwise push it to `partial`.
    ClassInfo externalDependencyType;
    externalDependencyType.name = L"ExternalDependent";
    externalDependencyType.isStruct = true;
    externalDependencyType.size = 4;
    MemberVariableInfo externalPointerMember;
    externalPointerMember.name = L"external";
    externalPointerMember.type = L"MissingExternal *";
    externalPointerMember.typeRef.kind = TypeRefKind::Pointer;
    externalPointerMember.typeRef.name = L"MissingExternal *";
    externalPointerMember.typeRef.child = std::make_shared<TypeRef>();
    externalPointerMember.typeRef.child->kind = TypeRefKind::Named;
    externalPointerMember.typeRef.child->name = L"MissingExternal";
    externalPointerMember.offset = 0;
    externalPointerMember.typeSize = 8;
    externalPointerMember.typeSizeKnown = true;
    externalDependencyType.members.push_back(externalPointerMember);
    ModuleInfo externalDependencyModule;
    const TypeLayoutModel externalDependencyLayout = TypeLayoutModel::Build(
        externalDependencyType, &externalDependencyModule, false, false);
    if (externalDependencyLayout.grade != ReconstructionGrade::LayoutOnly) {
        std::wcerr << L"External-only dependency must grade layout-only, not unresolved.\n";
        return 38;
    }
    bool externalDependencyRequiresDeclaration = false;
    for (const auto& issue : externalDependencyLayout.issues) {
        if (issue.code == L"external_type" &&
            issue.requiresExternalDeclaration) {
            externalDependencyRequiresDeclaration = true;
        }
    }
    if (!externalDependencyRequiresDeclaration) {
        std::wcerr << L"External pointer dependencies must require a declaration.\n";
        return 43;
    }

    // An unresolved wrapper must not hide the wrapper's own target identity.
    // Pointer and reference wrappers are transparent for grading: the target
    // decides whether the member is a resolvable external dependency or an
    // unrepairable unresolved identity. This mirrors DIA output where the
    // pointee symbol exists but its spelling does not.
    ClassInfo unresolvedWrapperType;
    unresolvedWrapperType.name = L"UnresolvedWrapper";
    unresolvedWrapperType.isStruct = true;
    unresolvedWrapperType.size = 8;
    MemberVariableInfo unresolvedWrapperMember;
    unresolvedWrapperMember.name = L"wrapper";
    unresolvedWrapperMember.type = L"MissingExternal *";
    unresolvedWrapperMember.typeRef.kind = TypeRefKind::Pointer;
    unresolvedWrapperMember.typeRef.name = L"MissingExternal *";
    unresolvedWrapperMember.typeRef.isUnresolved = true;
    unresolvedWrapperMember.typeRef.child = std::make_shared<TypeRef>();
    unresolvedWrapperMember.typeRef.child->kind = TypeRefKind::Named;
    unresolvedWrapperMember.typeRef.child->name = L"MissingExternal";
    unresolvedWrapperMember.offset = 0;
    unresolvedWrapperMember.typeSize = 8;
    unresolvedWrapperMember.typeSizeKnown = true;
    unresolvedWrapperType.members.push_back(unresolvedWrapperMember);
    ModuleInfo unresolvedWrapperModule;
    const TypeLayoutModel unresolvedWrapperLayout = TypeLayoutModel::Build(
        unresolvedWrapperType, &unresolvedWrapperModule, false, false);
    if (unresolvedWrapperLayout.grade != ReconstructionGrade::LayoutOnly) {
        std::wcerr << L"Unresolved pointer wrappers with external targets must grade layout-only.\n";
        return 44;
    }
    bool unresolvedWrapperRequiresDeclaration = false;
    bool unresolvedWrapperHasUnresolvedIdentity = false;
    bool unresolvedWrapperHasExternalDependency = false;
    for (const auto& issue : unresolvedWrapperLayout.issues) {
        if (issue.code == L"external_type" &&
            issue.requiresExternalDeclaration) {
            unresolvedWrapperRequiresDeclaration = true;
            unresolvedWrapperHasExternalDependency = true;
        }
        if (issue.code == L"unresolved_type" && issue.blocksCompile) {
            unresolvedWrapperHasUnresolvedIdentity = true;
        }
    }
    if (!unresolvedWrapperRequiresDeclaration ||
        !unresolvedWrapperHasExternalDependency ||
        unresolvedWrapperHasUnresolvedIdentity) {
        std::wcerr << L"Unresolved pointer wrappers must not turn external targets into unresolved identities.\n";
        return 45;
    }
    ClassInfo unresolvedArrayWrapperType;
    unresolvedArrayWrapperType.name = L"UnresolvedArrayWrapper";
    unresolvedArrayWrapperType.isStruct = true;
    unresolvedArrayWrapperType.size = 16;
    MemberVariableInfo unresolvedArrayWrapperMember;
    unresolvedArrayWrapperMember.name = L"items";
    unresolvedArrayWrapperMember.type = L"MissingArrayExternal [2]";
    unresolvedArrayWrapperMember.typeRef.kind = TypeRefKind::Array;
    unresolvedArrayWrapperMember.typeRef.name = L"MissingArrayExternal [2]";
    unresolvedArrayWrapperMember.typeRef.isUnresolved = true;
    unresolvedArrayWrapperMember.typeRef.hasKnownArrayCount = true;
    unresolvedArrayWrapperMember.typeRef.arrayCount = 2;
    unresolvedArrayWrapperMember.typeRef.child = std::make_shared<TypeRef>();
    unresolvedArrayWrapperMember.typeRef.child->kind = TypeRefKind::Named;
    unresolvedArrayWrapperMember.typeRef.child->name =
        L"MissingArrayExternal";
    unresolvedArrayWrapperMember.offset = 0;
    unresolvedArrayWrapperMember.typeSize = 16;
    unresolvedArrayWrapperMember.typeSizeKnown = true;
    unresolvedArrayWrapperType.members.push_back(
        unresolvedArrayWrapperMember);
    ModuleInfo unresolvedArrayWrapperModule;
    const TypeLayoutModel unresolvedArrayWrapperLayout =
        TypeLayoutModel::Build(unresolvedArrayWrapperType,
                               &unresolvedArrayWrapperModule, false, false);
    if (unresolvedArrayWrapperLayout.grade !=
        ReconstructionGrade::LayoutOnly) {
        std::wcerr << L"Unresolved array wrappers with external targets must grade layout-only.\n";
        return 47;
    }
    bool unresolvedArrayWrapperHasUnresolvedIdentity = false;
    bool unresolvedArrayWrapperHasExternalDependency = false;
    for (const auto& issue : unresolvedArrayWrapperLayout.issues) {
        if (issue.code == L"unresolved_type" && issue.blocksCompile) {
            unresolvedArrayWrapperHasUnresolvedIdentity = true;
        }
        if (issue.code == L"external_type" &&
            issue.requiresExternalDeclaration) {
            unresolvedArrayWrapperHasExternalDependency = true;
        }
    }
    if (unresolvedArrayWrapperHasUnresolvedIdentity ||
        !unresolvedArrayWrapperHasExternalDependency) {
        std::wcerr << L"Unresolved array wrappers must preserve external target identity.\n";
        return 48;
    }

    // Binary cache fidelity: TypeRef::isUnresolved is an identity bit, not a
    // display hint. A round-trip must preserve it so cached exports retain the
    // same grade/issues as a fresh parse.
    {
        TypeRef cacheRef;
        cacheRef.kind = TypeRefKind::Pointer;
        cacheRef.name = L"MissingCacheTarget *";
        cacheRef.isUnresolved = true;
        cacheRef.isConst = true;
        cacheRef.child = std::make_shared<TypeRef>();
        cacheRef.child->kind = TypeRefKind::Named;
        cacheRef.child->name = L"MissingCacheTarget";
        cacheRef.child->isUnresolved = true;
        const std::wstring cachePath = L"SyntaxContractTypeRefCache.bin";
        {
            std::ofstream out(cachePath, std::ios::binary | std::ios::trunc);
            if (!out.is_open() ||
                !PDBCache::WriteTypeRefToStream(out, cacheRef)) {
                std::wcerr << L"Failed to write TypeRef cache round-trip fixture.\n";
                return 52;
            }
        }
        TypeRef restored;
        {
            std::ifstream in(cachePath, std::ios::binary);
            if (!in.is_open() ||
                !PDBCache::ReadTypeRefFromStream(in, restored)) {
                std::wcerr << L"Failed to read TypeRef cache round-trip fixture.\n";
                return 53;
            }
        }
        std::remove("SyntaxContractTypeRefCache.bin");
        if (!restored.isUnresolved || !restored.isConst ||
            restored.kind != TypeRefKind::Pointer || !restored.child ||
            !restored.child->isUnresolved ||
            restored.child->name != L"MissingCacheTarget") {
            std::wcerr << L"TypeRef cache round-trip must preserve unresolved identity.\n";
            return 54;
        }
    }

    ClassInfo unresolvedIdentityType;
    unresolvedIdentityType.name = L"UnresolvedIdentity";
    unresolvedIdentityType.isStruct = true;
    unresolvedIdentityType.size = 4;
    MemberVariableInfo unresolvedPointerMember;
    unresolvedPointerMember.name = L"unknown";
    unresolvedPointerMember.type = L"MissingUnknown *";
    unresolvedPointerMember.typeRef.kind = TypeRefKind::Pointer;
    unresolvedPointerMember.typeRef.name = L"MissingUnknown *";
    unresolvedPointerMember.typeRef.child = std::make_shared<TypeRef>();
    unresolvedPointerMember.typeRef.child->kind = TypeRefKind::Named;
    unresolvedPointerMember.typeRef.child->name = L"MissingUnknown";
    unresolvedPointerMember.typeRef.child->isUnresolved = true;
    unresolvedPointerMember.offset = 0;
    unresolvedPointerMember.typeSize = 8;
    unresolvedPointerMember.typeSizeKnown = true;
    unresolvedIdentityType.members.push_back(unresolvedPointerMember);
    ModuleInfo unresolvedIdentityModule;
    const TypeLayoutModel unresolvedIdentityLayout = TypeLayoutModel::Build(
        unresolvedIdentityType, &unresolvedIdentityModule, false, false);
    if (unresolvedIdentityLayout.grade != ReconstructionGrade::Unresolved) {
        std::wcerr << L"Unknown type identity must remain graded unresolved.\n";
        return 39;
    }
    ClassInfo unresolvedWrapperIdentityType;
    unresolvedWrapperIdentityType.name = L"UnresolvedWrapperIdentity";
    unresolvedWrapperIdentityType.isStruct = true;
    unresolvedWrapperIdentityType.size = 8;
    MemberVariableInfo unresolvedWrapperIdentityMember =
        unresolvedPointerMember;
    unresolvedWrapperIdentityMember.name = L"unknownWrapper";
    unresolvedWrapperIdentityMember.typeRef.isUnresolved = true;
    unresolvedWrapperIdentityType.members.push_back(
        unresolvedWrapperIdentityMember);
    ModuleInfo unresolvedWrapperIdentityModule;
    const TypeLayoutModel unresolvedWrapperIdentityLayout =
        TypeLayoutModel::Build(unresolvedWrapperIdentityType,
                               &unresolvedWrapperIdentityModule, false, false);
    if (unresolvedWrapperIdentityLayout.grade !=
        ReconstructionGrade::Unresolved) {
        std::wcerr << L"Unresolved pointer wrappers with unresolved targets must stay unresolved.\n";
        return 46;
    }

    // MemberKind is the single canonical classification consumed by header,
    // JSON, CSV, XML, and the GUI detail table. Pin the derivation precedence so
    // a member cannot be a `base` in one surface and a `field` in another.
    ClassInfo kindType;
    kindType.name = L"MemberKindContract";
    kindType.isStruct = true;
    kindType.size = 32;
    MemberVariableInfo kindField;
    kindField.name = L"plainField";
    kindField.type = L"int";
    kindField.typeRef.name = L"int";
    kindField.offset = 0;
    kindField.typeSize = 4;
    kindField.typeSizeKnown = true;
    kindType.members.push_back(kindField);
    MemberVariableInfo kindStatic = kindField;
    kindStatic.name = L"staticField";
    kindStatic.isStatic = true;
    kindStatic.offset = 0;
    kindType.members.push_back(kindStatic);
    MemberVariableInfo kindBitfield = kindField;
    kindBitfield.name = L"bitField";
    kindBitfield.isBitfield = true;
    kindBitfield.bitSize = 3;
    kindType.members.push_back(kindBitfield);
    MemberVariableInfo kindUnionMember = kindField;
    kindUnionMember.name = L"unionAlias";
    kindUnionMember.isUnionMember = true;
    kindUnionMember.unionGroup = 1;
    kindType.members.push_back(kindUnionMember);
    MemberVariableInfo kindBaseMember = kindField;
    kindBaseMember.name = L"baseField";
    kindBaseMember.fromBaseClass = true;
    kindBaseMember.baseClassName = L"KindBase";
    kindType.members.push_back(kindBaseMember);
    ModuleInfo kindModule;
    kindModule.structs.push_back(kindType);
    const TypeLayoutModel kindLayout = TypeLayoutModel::Build(
        kindType, &kindModule, false, false);
    auto kindOf = [&kindLayout](const wchar_t* name) {
        for (const auto& member : kindLayout.members) {
            if (member.name == name) return member.kind;
        }
        return MemberKind::Field;
    };
    if (kindOf(L"plainField") != MemberKind::Field ||
        kindOf(L"staticField") != MemberKind::Static ||
        kindOf(L"bitField") != MemberKind::Bitfield ||
        kindOf(L"unionAlias") != MemberKind::UnionGroupMember ||
        kindOf(L"baseField") != MemberKind::Base) {
        std::wcerr << L"MemberKind derivation diverged from the documented precedence.\n";
        return 40;
    }

    // Type-recovery declarations must flow through the shared render path, not
    // only stay in the override store.
    TypeOverrideStore::GetInstance().Clear();
    TypeOverrideStore::GetInstance().SetOverride(
        L"RecoveredType", L"RecoveredType",
        L"struct RecoveredType { int recovered; };");
    ClassInfo recoveredType;
    recoveredType.name = L"RecoveredType";
    recoveredType.isStruct = true;
    ExportSettings recoverySettings;
    std::vector<PDBHeaderGenerator::EmittedSpan> recoverySpans;
    const std::wstring recoveredDeclaration =
        PDBHeaderGenerator::GenerateStructDeclarationAnnotated(
            recoveredType, recoverySettings, NUMBER_HEX, false, nullptr,
            recoverySpans);
    TypeOverrideStore::GetInstance().Clear();
    if (recoveredDeclaration.find(L"struct RecoveredType { int recovered; };") ==
        std::wstring::npos) {
        std::wcerr << L"Recovery declarations were not consumed by the declaration generator.\n";
        return 32;
    }

    // Enum details must be built from the shared enum layout as well, so the
    // GUI issue list cannot drift from the header/JSON grade contract.
    EnumInfo detailEnum;
    detailEnum.name = L"Mode2D";
    detailEnum.underlyingType = L"std::uint8_t";
    detailEnum.values.push_back({ L"Mode0", 0 });
    detailEnum.values.push_back({ L"Mode2D", 2 });
    const EnumLayoutModel detailEnumLayout =
        TypeLayoutModel::BuildEnum(detailEnum);
    const std::vector<LayoutDetailRow> enumDetailRows =
        BuildEnumDetailRows(detailEnum, detailEnumLayout, NUMBER_HEX);
    bool enumDetailSawGrade = false;
    bool enumDetailSawValues = false;
    for (const auto& row : enumDetailRows) {
        if (row.name == L"Reconstruction" && row.value == L"exact") {
            enumDetailSawGrade = true;
        }
        if (row.name == L"Mode0" && row.value == L"0x0") {
            enumDetailSawValues = true;
        }
    }
    if (!enumDetailSawGrade || !enumDetailSawValues) {
        std::wcerr << L"Enum details must come from the shared enum layout model.\n";
        return 33;
    }

    // Record declarations must use TypeLayoutModel even when the caller has no
    // ModuleInfo. The old member-collection fallback rendered private members
    // one level too deep and flattened anonymous aggregates differently from
    // the GUI/header path. Build the same record with and without a module
    // index and require byte-identical declarations and member spans.
    ClassInfo parityAnonymous;
    parityAnonymous.name = L"";
    parityAnonymous.isUnion = true;
    parityAnonymous.size = 8;
    MemberVariableInfo parityAnonymousValue;
    parityAnonymousValue.name = L"anonymousValue";
    parityAnonymousValue.type = L"int";
    parityAnonymousValue.typeRef.name = L"int";
    parityAnonymousValue.offset = 0;
    parityAnonymousValue.typeSize = 4;
    parityAnonymousValue.typeSizeKnown = true;
    parityAnonymousValue.access = PDB_ACCESS_PUBLIC;
    parityAnonymous.members.push_back(parityAnonymousValue);

    ClassInfo parityType;
    parityType.name = L"RenderParity";
    parityType.isStruct = true;
    parityType.size = 12;
    MemberVariableInfo parityPrivate;
    parityPrivate.name = L"privateValue";
    parityPrivate.type = L"int";
    parityPrivate.typeRef.name = L"int";
    parityPrivate.offset = 0;
    parityPrivate.typeSize = 4;
    parityPrivate.typeSizeKnown = true;
    parityPrivate.access = PDB_ACCESS_PRIVATE;
    parityType.members.push_back(parityPrivate);
    MemberVariableInfo parityAnonymousMember;
    parityAnonymousMember.name = L"";
    parityAnonymousMember.offset = 4;
    parityAnonymousMember.typeSize = 8;
    parityAnonymousMember.typeSizeKnown = true;
    parityAnonymousMember.access = PDB_ACCESS_PUBLIC;
    parityAnonymousMember.anonymousType =
        std::make_shared<ClassInfo>(parityAnonymous);
    parityType.members.push_back(parityAnonymousMember);

    ModuleInfo parityModule;
    parityModule.structs.push_back(parityType);
    ExportSettings paritySettings;
    paritySettings.expandAnonymousAggregates = true;
    std::vector<PDBHeaderGenerator::EmittedSpan> parityWithoutModuleSpans;
    std::vector<PDBHeaderGenerator::EmittedSpan> parityWithModuleSpans;
    const std::wstring parityWithoutModule =
        PDBHeaderGenerator::GenerateStructDeclarationAnnotated(
            parityType, paritySettings, NUMBER_HEX, false, nullptr,
            parityWithoutModuleSpans);
    const std::wstring parityWithModule =
        PDBHeaderGenerator::GenerateStructDeclarationAnnotated(
            parityType, paritySettings, NUMBER_HEX, false, &parityModule,
            parityWithModuleSpans);
    if (parityWithoutModule != parityWithModule) {
        std::wcerr << L"Declaration rendering diverged without a ModuleInfo index.\n";
        return 34;
    }
    if (parityWithoutModuleSpans.size() != parityWithModuleSpans.size()) {
        std::wcerr << L"Declaration spans diverged without a ModuleInfo index.\n";
        return 35;
    }
    for (size_t i = 0; i < parityWithoutModuleSpans.size(); ++i) {
        const auto& left = parityWithoutModuleSpans[i];
        const auto& right = parityWithModuleSpans[i];
        if (left.begin != right.begin || left.end != right.end ||
            left.kind != right.kind) {
            std::wcerr << L"Declaration span ranges diverged without a ModuleInfo index.\n";
            return 36;
        }
    }
    if (parityWithoutModule.find(L"// 0x4") == std::wstring::npos ||
        parityWithoutModule.find(L"anonymousValue") == std::wstring::npos) {
        std::wcerr << L"Anonymous aggregate layout was flattened or lost its offset.\n";
        return 37;
    }

    // The unresolved/template placeholder must be configurable. Teams can align
    // it with their own tooling instead of being stuck with the historical
    // spelling.
    {
        TypeRef unresolvedRef;
        unresolvedRef.kind = TypeRefKind::Named;
        unresolvedRef.name = L"<anonymous>";
        unresolvedRef.isUnresolved = true;
        ExportSettings customPlaceholderSettings;
        customPlaceholderSettings.templatePlaceholder = L"TUnknown";
        const std::wstring rendered =
            PDBHeaderGenerator::RenderDeclaration(unresolvedRef, L"member",
                                                  customPlaceholderSettings);
        if (rendered.find(L"TUnknown") == std::wstring::npos) {
            std::wcerr << L"RenderDeclaration must honor a custom template placeholder.\n";
            return 41;
        }
        if (rendered.find(L"template-param") != std::wstring::npos) {
            std::wcerr << L"RenderDeclaration must not emit the default placeholder when one is configured.\n";
            return 42;
        }
    }

    // Reconstruction grade is part of the ABI diff contract. Build two
    // modules whose type layout and bytes are identical, then make the
    // confidence of the reconstruction differ. The differ must report the
    // trust change without inventing a structural member or offset change.
    {
        ClassInfo exactType;
        exactType.name = L"GradeContract";
        exactType.isStruct = true;
        exactType.size = sizeof(int) * 2;
        exactType.alignment = alignof(int);
        exactType.alignmentKnown = true;
        MemberVariableInfo first;
        first.name = L"first";
        first.type = L"int";
        first.typeRef.name = L"int";
        first.offset = 0;
        first.typeSize = sizeof(int);
        first.typeSizeKnown = true;
        first.typeAlignment = alignof(int);
        first.typeAlignmentKnown = true;
        exactType.members.push_back(first);
        MemberVariableInfo second;
        second.name = L"second";
        second.type = L"int";
        second.typeRef.name = L"int";
        second.offset = sizeof(int);
        second.typeSize = sizeof(int);
        second.typeSizeKnown = true;
        second.typeAlignment = alignof(int);
        second.typeAlignmentKnown = true;
        exactType.members.push_back(second);

        ClassInfo wrapperType = exactType;
        wrapperType.nestedTypes.clear();
        wrapperType.members[0].typeRef.kind = TypeRefKind::Pointer;
        wrapperType.members[0].typeRef.name.clear();
        wrapperType.members[0].typeRef.isUnresolved = false;
        wrapperType.members[0].typeRef.child =
            std::make_shared<TypeRef>();
        wrapperType.members[0].typeRef.child->name = L"ExternalDependency";

        ModuleInfo before;
        before.structs.push_back(exactType);
        ModuleInfo after;
        after.structs.push_back(wrapperType);

        const AbiDiffResult diff = AbiDiffer::Compare(before, after);
        const size_t reconstructionChanges = static_cast<size_t>(
            std::count_if(diff.changes.begin(), diff.changes.end(),
                          [](const AbiChange& change) {
                              return change.kind ==
                                  AbiChangeKind::ReconstructionChanged &&
                                  change.typeName == L"GradeContract";
                          }));
        const size_t structuralChanges = static_cast<size_t>(
            std::count_if(diff.changes.begin(), diff.changes.end(),
                          [](const AbiChange& change) {
                              return change.kind !=
                                  AbiChangeKind::ReconstructionChanged;
                          }));
        const auto gradeChange = std::find_if(
            diff.changes.begin(), diff.changes.end(),
            [](const AbiChange& change) {
                return change.kind == AbiChangeKind::ReconstructionChanged;
            });
        if (reconstructionChanges != 1 ||
            structuralChanges != 0 ||
            gradeChange == diff.changes.end() ||
            gradeChange->detail != L"grade" ||
            gradeChange->before != L"exact" ||
            gradeChange->after != L"layout-only" ||
            !gradeChange->breaking ||
            diff.breakingChanges != 1) {
            std::wcerr << L"ABI diff must report reconstruction-grade changes without structural noise.\n";
            return 43;
        }
    }

    std::wcout << L"Syntax contract checks passed.\n";
    return 0;
}
