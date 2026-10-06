#pragma once

#include "PDBData.h"
#include "ConfigManager.h"
#include "TypeLayoutModel.h"
#include <string>
#include <fstream>
#include <sstream>

class PDBHeaderGenerator {
public:
    // Emitted-token recorder. The header generator advances the string stream
    // and reports the range of each token it knows the kind of, so callers can
    // colour the header without re-lexing the rendered text.
    struct EmittedSpan {
        size_t begin = 0;
        size_t end = 0;
        SyntaxKind kind = SyntaxKind::Identifier;
    };
    // Render a record and capture authoritative token ranges. `spans` is
    // appended to; positions are relative to the returned declaration text.
    static std::wstring GenerateStructDeclarationAnnotated(
        const ClassInfo& structInfo, const ExportSettings& settings,
        NumberDisplayMode numberMode, bool expandBaseClasses,
        const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans);
    static std::wstring GenerateClassDeclarationAnnotated(
        const ClassInfo& classInfo, const ExportSettings& settings,
        NumberDisplayMode numberMode, bool expandBaseClasses,
        const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans);
    static std::wstring GenerateUnionDeclarationAnnotated(
        const ClassInfo& unionInfo, const ExportSettings& settings,
        NumberDisplayMode numberMode, bool expandBaseClasses,
        const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans);

    // Render the full class/struct/union document the header view shows: the
    // auto-generated banner, the graded declaration, the virtual-function
    // table, and the additional-information block. Every token the generator
    // knows the kind of (record name, base names, member types, function names,
    // qualified spellings, comments, literals, keywords) is reported through
    // `spans`, so the view colors the document from parsed data instead of
    // re-lexing the assembled text. Positions are relative to the returned
    // string.
    static std::wstring GenerateClassHeaderViewDocument(
        const ClassInfo& classInfo, const ExportSettings& settings,
        NumberDisplayMode numberMode, bool expandBaseClasses,
        const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans);

    // Header-view documents for enums, functions, and global variables. Like
    // the class document, each reports a span for every token whose kind the
    // parsed record already knows, so those views colour from data too.
    static std::wstring GenerateEnumHeaderViewDocument(
        const EnumInfo& enumInfo, const ExportSettings& settings,
        NumberDisplayMode numberMode, std::vector<EmittedSpan>& spans);
    static std::wstring GenerateFunctionHeaderViewDocument(
        const FunctionInfo& func, NumberDisplayMode numberMode,
        std::vector<EmittedSpan>& spans);
    static std::wstring GenerateGlobalVariableHeaderViewDocument(
        const GlobalVariableInfo& var, NumberDisplayMode numberMode,
        std::vector<EmittedSpan>& spans);

    static bool WriteTextFileUtf8(const std::wstring& filePath, const std::wstring& content);
    static bool GenerateClassHeader(const ClassInfo& classInfo, const std::wstring& filePath, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static bool GenerateAllHeaders(const ModuleInfo& moduleInfo, const std::wstring& directoryPath, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false);
    static bool GenerateClassHeader(const ClassInfo& classInfo, const std::wstring& filePath, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static bool GenerateAllHeaders(const ModuleInfo& moduleInfo, const std::wstring& directoryPath, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false);
    static bool GenerateFullHeader(const ModuleInfo& moduleInfo, const std::wstring& filePath, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false);
    static bool GenerateEnumsHeader(const ModuleInfo& moduleInfo, const std::wstring& filePath, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false);
    static bool GenerateExplicitEnumsHeader(const ModuleInfo& moduleInfo, const std::wstring& filePath, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false);
    static std::wstring GenerateClassDeclaration(const ClassInfo& classInfo, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateStructDeclaration(const ClassInfo& structInfo, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateUnionDeclaration(const ClassInfo& unionInfo, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateEnumDeclaration(const EnumInfo& enumInfo, NumberDisplayMode numberMode = NUMBER_HEX);
    static std::wstring GenerateClassDeclaration(const ClassInfo& classInfo, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateStructDeclaration(const ClassInfo& structInfo, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateUnionDeclaration(const ClassInfo& unionInfo, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX, bool expandBaseClasses = false, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring GenerateEnumDeclaration(const EnumInfo& enumInfo, const ExportSettings& settings, NumberDisplayMode numberMode = NUMBER_HEX);
    static std::wstring GeneratePureCStructDeclaration(const ClassInfo& classInfo, const ExportSettings& settings, NumberDisplayMode numberMode, const ModuleInfo* moduleInfo = nullptr);
    static std::wstring FormatNumber(ULONGLONG value, NumberDisplayMode mode);
    static std::wstring FormatOffset(LONG offset, NumberDisplayMode mode);
    static std::wstring FormatOffset(LONG offset, NumberDisplayMode mode, bool reconstructed = false);
    static std::wstring BuildReconstructionBanner(const TypeLayoutModel& layout);
    static LONG ResolveOffset(LONG offset, LONG baseOffset = 0);
    static std::wstring FlattenName(const std::wstring& name);
    // Convert a PDB type spelling into a C++ declaration. A name that already
    // contains template syntax is emitted intact so consumers see
    // GoldenTemplate<int> instead of a flattened GoldenTemplate_int_ alias.
    static std::wstring ProcessTypeName(const std::wstring& name, const ExportSettings& settings);
    static std::wstring ProcessDeclarationName(const std::wstring& name, const ExportSettings& settings);
    static std::wstring RenderDeclaration(const TypeRef& type, const std::wstring& name);
    static std::wstring RenderDeclaration(const TypeRef& type, const std::wstring& name,
                                          bool annotateUnresolved);
    // Settings-aware overload: uses ExportSettings::templatePlaceholder for
    // unresolved/template positions instead of the historical default.
    static std::wstring RenderDeclaration(const TypeRef& type, const std::wstring& name,
                                          const ExportSettings& settings);
    // Returns a user-supplied full declaration for a type when one exists in
    // the shared override store. Callers should prefer this over regenerating a
    // declaration for records DIA could not reconstruct.
    static bool TryRenderOverrideDeclaration(const std::wstring& originalName,
                                             std::wstring& declaration);
    static std::wstring RemoveVoidParams(const std::wstring& signature);
    static std::wstring AccessTypeToString(AccessType access);
    static void CollectAllMembersFromOffsetZero(const ClassInfo& classInfo,
                                                const ModuleInfo* moduleInfo,
                                                const std::wstring& sourceBaseName,
                                                std::vector<MemberVariableInfo>& out);

private:
    static std::wstring EscapeForHeader(const std::wstring& str);
    static const ClassInfo* FindClassInfo(const std::wstring& className, const ModuleInfo* moduleInfo);
    static std::wstring GetIndent(const ExportSettings& settings, int level);
};
