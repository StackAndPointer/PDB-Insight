#include "PDBHeaderGenerator.h"
#include "PDBParser.h"
#include "TypeLayoutModel.h"
#include "LanguageManager.h"
#include "TypeOverrideStore.h"
#include <algorithm>
#include <set>
#include <map>
#include <functional>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <windows.h>

namespace {
std::wstring RenderCType(const TypeLayoutMember& member, const std::wstring& name) {
    const std::wstring type = member.type;
    const bool pointer = type.find(L'*') != std::wstring::npos ||
                         member.typeRef.kind == TypeRefKind::Pointer ||
                         member.typeRef.kind == TypeRefKind::Reference;
    if (pointer) return L"void *" + name;
    if (type.find(L"<") != std::wstring::npos || type.find(L">") != std::wstring::npos ||
        type.find(L"::") != std::wstring::npos || type.find(L"std__") != std::wstring::npos) {
        if (member.size > 0) return L"unsigned char " + name + L"[" + std::to_wstring(member.size) + L"]";
        return L"unsigned char " + name;
    }
    if (type == L"bool") return L"uint8_t " + name;
    const bool builtin = type == L"char" || type == L"signed char" || type == L"unsigned char" ||
        type == L"short" || type == L"unsigned short" || type == L"int" ||
        type == L"unsigned int" || type == L"long" || type == L"unsigned long" ||
        type == L"long long" || type == L"unsigned long long" || type == L"float" ||
        type == L"double" || type == L"wchar_t" || type == L"uint8_t" || type == L"int8_t" ||
        type == L"uint16_t" || type == L"int16_t" || type == L"uint32_t" || type == L"int32_t" ||
        type == L"uint64_t" || type == L"int64_t";
    if (!builtin && member.size > 0) {
        return L"unsigned char " + name + L"[" + std::to_wstring(member.size) + L"]";
    }
    return builtin ? type + L" " + name : L"unsigned char " + name;
}

std::wstring RenderTypeQualifiers(const TypeRef& type) {
    std::wstring qualifiers;
    if (type.isConst) qualifiers += L"const ";
    if (type.isVolatile) qualifiers += L"volatile ";
    return qualifiers;
}

std::wstring RenderDeclarationImpl(
    const TypeRef& type, const std::wstring& name, bool annotateUnresolved,
    const std::wstring& placeholder = L"/* template-param */") {
    switch (type.kind) {
    case TypeRefKind::Pointer:
    case TypeRefKind::Reference: {
        std::wstring declarator;
        if (type.kind == TypeRefKind::Reference) {
            declarator = name.empty() ? L"" : name;
            declarator += type.isRValueReference ? L"&&" : L"&";
        } else {
            declarator = L"*" + name;
            if (type.isConst) declarator += L" const";
            if (type.isVolatile) declarator += L" volatile";
        }
        if (type.child && (type.child->kind == TypeRefKind::Array ||
                           type.child->kind == TypeRefKind::Function)) {
            declarator = L"(" + declarator + L")";
        }
        if (type.child) {
            return RenderDeclarationImpl(*type.child, declarator, annotateUnresolved, placeholder);
        }
        return RenderTypeQualifiers(type) + declarator;
    }
    case TypeRefKind::Array: {
        std::wstring suffix = L"[";
        if (type.hasKnownArrayCount) suffix += std::to_wstring(type.arrayCount);
        suffix += L"]";
        return type.child ? RenderDeclarationImpl(*type.child, name + suffix, annotateUnresolved, placeholder)
                          : RenderTypeQualifiers(type) + name + suffix;
    }
    case TypeRefKind::Function: {
        std::wstring parameters = L"(";
        for (size_t i = 0; i < type.functionParameters.size(); ++i) {
            if (i > 0) parameters += L", ";
            parameters += RenderDeclarationImpl(type.functionParameters[i], L"", annotateUnresolved, placeholder);
        }
        if (type.isVariadic) {
            parameters += type.functionParameters.empty() ? L"..." : L", ...";
        }
        parameters += L")";
        return type.child ? RenderDeclarationImpl(*type.child, name + parameters, annotateUnresolved, placeholder)
                          : RenderTypeQualifiers(type) + name + parameters;
    }
    case TypeRefKind::Named:
    default: {
        std::wstring renderedName = TypeOverrideStore::GetInstance().ResolveName(type.name);
        if (annotateUnresolved &&
            (type.isUnresolved || renderedName.empty() ||
             renderedName == L"anonymous" ||
             renderedName.find(L"<anonymous") != std::wstring::npos ||
             renderedName.find(L"<unnamed") != std::wstring::npos)) {
            // The PDB could not supply a usable spelling for this type. Emit a
            // single explicit placeholder so the declaration stays readable and
            // the reconstruction grade stays honest.
            renderedName = placeholder.empty() ? L"/* template-param */" : placeholder;
        }
        std::wstring baseType = RenderTypeQualifiers(type) + renderedName;
        if (baseType.empty()) return name;
        return name.empty() ? baseType : baseType + L" " + name;
    }
    }
}

// Emit `type.name` and record, while writing, the exact range of the type
// spelling and the declarator name. This lets the function/global header views
// colour from the parsed TypeRef instead of re-finding names in the finished
// text.
void AppendDeclarationAnnotated(std::wostringstream& ss, const TypeRef& type,
                                const std::wstring& name,
                                std::vector<PDBHeaderGenerator::EmittedSpan>* spans) {
    if (!spans) {
        ss << PDBHeaderGenerator::RenderDeclaration(type, name);
        return;
    }
    const std::wstring rendered = PDBHeaderGenerator::RenderDeclaration(type, name);
    const size_t begin = ss.str().size();
    ss << rendered;
    const std::wstring typeSpelling = PDBHeaderGenerator::RenderDeclaration(type, L"");
    if (!typeSpelling.empty()) {
        const size_t pos = rendered.find(typeSpelling);
        if (pos != std::wstring::npos) {
            spans->push_back({ begin + pos, begin + pos + typeSpelling.size(),
                               SyntaxKind::Type });
        }
    }
    if (!name.empty()) {
        const size_t pos = rendered.rfind(name);
        if (pos != std::wstring::npos) {
            spans->push_back({ begin + pos, begin + pos + name.size(),
                               SyntaxKind::Identifier });
        }
    }
    if (type.kind == TypeRefKind::Function && !name.empty()) {
        // A function pointer parameter is a function kind: keep the declarator
        // highlighted as a function instead of a plain identifier.
        const size_t pos = rendered.rfind(name);
        if (pos != std::wstring::npos) {
            spans->push_back({ begin + pos, begin + pos + name.size(),
                               SyntaxKind::Function });
        }
    }
}
void AppendAccessLabel(std::wostringstream& ss, AccessType access, int indentLevel) {
    const std::wstring label = PDBHeaderGenerator::AccessTypeToString(access);
    if (label.empty()) return;
    ss << std::wstring(indentLevel * 4, L' ') << label << L":\r\n";
}

std::wstring BuildBaseList(const ClassInfo& classInfo, const ExportSettings& settings,
                           bool includeAccess);
void AppendLayoutTypeDeclarations(std::wostringstream& ss,
                                  const std::vector<ClassInfo>& nestedTypes,
                                  const ExportSettings& settings,
                                  NumberDisplayMode numberMode,
                                  int indentLevel,
                                  const ModuleInfo* moduleInfo);
void AppendLayoutMembers(std::wostringstream& ss,
                         const std::vector<TypeLayoutMember>& members,
                         NumberDisplayMode numberMode, int indentLevel,
                         bool includeOffset, AccessType defaultAccess,
                         const ExportSettings& settings,
                         bool forceAccessLabels,
                         LONG offsetBase,
                        bool bodyIndentApplied = true);
void AppendLayoutMembersAnnotated(
    std::wostringstream& ss, const std::vector<TypeLayoutMember>& members,
    NumberDisplayMode numberMode, int indentLevel, bool includeOffset,
    AccessType defaultAccess, const ExportSettings& settings,
    bool forceAccessLabels, LONG offsetBase, bool bodyIndentApplied,
    std::vector<PDBHeaderGenerator::EmittedSpan>* spans);
void AppendLayoutMemberDeclarationAnnotated(
    std::wostringstream& ss, const TypeLayoutMember& member,
    NumberDisplayMode numberMode, int indentLevel, bool includeOffset,
    const ExportSettings& settings, int extraIndent,
    std::vector<PDBHeaderGenerator::EmittedSpan>* spans);
void AppendLayoutMemberDeclaration(std::wostringstream& ss, const TypeLayoutMember& member,
                                   NumberDisplayMode numberMode, int indentLevel,
                                   bool includeOffset, const ExportSettings& settings,
                                   int extraIndent = 0) {
    AppendLayoutMemberDeclarationAnnotated(ss, member, numberMode, indentLevel,
                                           includeOffset, settings, extraIndent,
                                           nullptr);
}
void AppendLayoutMemberDeclarationAnnotated(
    std::wostringstream& ss, const TypeLayoutMember& member,
    NumberDisplayMode numberMode, int indentLevel, bool includeOffset,
    const ExportSettings& settings, int extraIndent,
    std::vector<PDBHeaderGenerator::EmittedSpan>* spans) {
    auto& lang = LanguageManager::GetInstance();
    const std::wstring indent((indentLevel + extraIndent) * 4, L' ');
    if (member.anonymousLayout && settings.expandAnonymousAggregates) {
        const ClassInfo& aggregate = *member.anonymousLayout;
        const AccessType defaultAccess = aggregate.isStruct || aggregate.isUnion
            ? PDB_ACCESS_PUBLIC : PDB_ACCESS_PRIVATE;
        ss << indent << (aggregate.isUnion ? L"union" : L"struct") << L"\r\n";
        ss << indent << L"{\r\n";
        std::vector<TypeLayoutMember> nested;
        nested.reserve(aggregate.members.size());
        for (const auto& child : aggregate.members) {
            TypeLayoutMember layoutChild;
            layoutChild.name = child.name;
            layoutChild.type = child.type;
            layoutChild.typeRef = child.typeRef;
            layoutChild.offset = child.offset;
            layoutChild.size = child.typeSize;
            layoutChild.alignment = child.typeAlignment;
            layoutChild.access = child.access;
            layoutChild.offsetKnown = !child.isStatic && child.offset >= 0;
            layoutChild.offsetReconstructed = child.offsetReconstructed;
            layoutChild.sizeKnown = child.typeSizeKnown;
            layoutChild.alignmentKnown = child.typeAlignmentKnown;
            layoutChild.isStatic = child.isStatic;
            layoutChild.isBitfield = child.isBitfield;
            layoutChild.isAnonymous = child.isAnonymous;
            layoutChild.unionGroup = child.unionGroup;
            layoutChild.isUnionMember = child.isUnionMember;
            layoutChild.anonymousGroup = child.anonymousGroup;
            layoutChild.fromBaseClass = child.fromBaseClass;
            layoutChild.baseClassName = child.baseClassName;
            layoutChild.bitPosition = child.bitPosition;
            layoutChild.bitSize = child.bitSize;
            layoutChild.anonymousLayout = child.anonymousType;
            // An anonymous aggregate is pushed by exactly one indentation level
            // at this render site, so its members must stay one level shallower
            // than the aggregate keyword.
            layoutChild.fromBaseClass = false;
            layoutChild.fromExpandedBase = false;
            layoutChild.baseClassName.clear();
            nested.push_back(std::move(layoutChild));
        }
        AppendLayoutMembersAnnotated(ss, nested, numberMode, indentLevel + 1,
                                     includeOffset, defaultAccess, settings,
                                     !aggregate.isStruct && !aggregate.isUnion,
                                     member.offsetKnown ? member.offset : 0, true,
                                     spans);
        ss << indent << L"};";
        if (includeOffset && member.offsetKnown) {
            ss << L" // " << PDBHeaderGenerator::FormatOffset(
                member.offset, numberMode, member.offsetReconstructed);
        }
        ss << L"\r\n";
        return;
    }

    if (member.anonymousLayout) {
        ss << indent << lang.GetString(
            L"comment_anonymous_aggregate_disabled",
            L"// Anonymous struct/union member (expansion disabled)");
        if (includeOffset && !member.isStatic && member.offsetKnown) {
            ss << L" // " << PDBHeaderGenerator::FormatOffset(
                member.offset, numberMode, member.offsetReconstructed);
        }
        ss << L"\r\n";
        return;
    }

    ss << indent;
    if (member.isStatic) ss << L"static ";
    if (spans) {
        // Record the rendered type spelling where it was actually emitted,
        // instead of re-finding it in the finished text.
        const std::wstring renderedType = PDBHeaderGenerator::RenderDeclaration(
            member.typeRef, L"", settings);
        const size_t declarationBegin = ss.str().size();
        ss << PDBHeaderGenerator::RenderDeclaration(
            member.typeRef, member.name, settings);
        if (!renderedType.empty()) {
            const std::wstring window = ss.str().substr(declarationBegin);
            const size_t typePos = window.find(renderedType);
            if (typePos != std::wstring::npos) {
                spans->push_back({ declarationBegin + typePos,
                                   declarationBegin + typePos + renderedType.size(),
                                   SyntaxKind::Type });
            }
        }
    } else {
        if (settings.idaCompatible || settings.standaloneHeader) {
            if (member.isBitfield) {
                const std::wstring storageType = L"uint64_t";
                ss << storageType << L" " << member.name;
            } else {
                ss << RenderCType(member, member.name);
            }
        } else {
            ss << PDBHeaderGenerator::RenderDeclaration(
                member.typeRef, member.name, settings);
        }
    }
    if (member.isBitfield && member.bitSize > 0) ss << L" : " << std::min<DWORD>(member.bitSize, 64);
    ss << L";";
    if (includeOffset && !member.isStatic && member.offsetKnown) {
        ss << L" // " << PDBHeaderGenerator::FormatOffset(
            member.offset, numberMode, member.offsetReconstructed);
    }
    ss << L"\r\n";
}

void AppendLayoutMembers(std::wostringstream& ss,
                         const std::vector<TypeLayoutMember>& members,
                         NumberDisplayMode numberMode, int indentLevel,
                         bool includeOffset, AccessType defaultAccess,
                         const ExportSettings& settings,
                         bool forceAccessLabels,
                         LONG offsetBase,
                         bool bodyIndentApplied) {
    AppendLayoutMembersAnnotated(ss, members, numberMode, indentLevel,
                                 includeOffset, defaultAccess, settings,
                                 forceAccessLabels, offsetBase,
                                 bodyIndentApplied, nullptr);
}
void AppendLayoutMembersAnnotated(std::wostringstream& ss,
                         const std::vector<TypeLayoutMember>& members,
                         NumberDisplayMode numberMode, int indentLevel,
                         bool includeOffset, AccessType defaultAccess,
                         const ExportSettings& settings,
                         bool forceAccessLabels,
                         LONG offsetBase,
                         bool bodyIndentApplied,
                         std::vector<PDBHeaderGenerator::EmittedSpan>* spans) {
    // Renderers that already advanced `indentLevel` past the opening brace of
    // an anonymous aggregate pass true here. Members then stay one level
    // shallower, matching the surrounding declaration instead of drifting one
    // extra level to the right.
    const int memberIndentLevel = bodyIndentApplied ? indentLevel : indentLevel + 1;
    AccessType currentAccess = PDB_ACCESS_UNKNOWN;
    std::wstring activeBaseClass;
    std::map<unsigned int, std::vector<const TypeLayoutMember*>> unionGroups;
    for (const auto& member : members) {
        if (member.isUnionMember && member.unionGroup != 0) {
            unionGroups[member.unionGroup].push_back(&member);
        }
    }

    std::set<unsigned int> emittedUnionGroups;
    auto emitUnionGroup = [&](unsigned int groupId) {
        if (groupId == 0 || !emittedUnionGroups.insert(groupId).second) return;
        const auto it = unionGroups.find(groupId);
        if (it == unionGroups.end()) return;

        const std::wstring unionIndent((memberIndentLevel + 1) * 4, L' ');
        ss << unionIndent
           << LanguageManager::GetInstance().GetString(
                  L"comment_flattened_anonymous_union",
                  L"// Flattened anonymous union restored from PDB offsets")
           << L"\r\n";
        ss << unionIndent << L"union\r\n";
        ss << unionIndent << L"{\r\n";
        for (const TypeLayoutMember* member : it->second) {
            TypeLayoutMember adjusted = *member;
            if (adjusted.offsetKnown && offsetBase != 0) {
                adjusted.offset = PDBHeaderGenerator::ResolveOffset(
                    adjusted.offset, offsetBase);
                adjusted.offsetKnown = adjusted.offset >= 0;
            }
            AppendLayoutMemberDeclarationAnnotated(
                ss, adjusted, numberMode, memberIndentLevel + 1, includeOffset,
                settings, 1, spans);
        }
        ss << unionIndent << L"};\r\n";
    };

    std::set<std::wstring> emittedMemberNames;
    for (const auto& member : members) {
        if (!member.name.empty() && !emittedMemberNames.insert(member.name).second) continue;
        if (member.fromBaseClass && member.baseClassName != activeBaseClass) {
            if (!activeBaseClass.empty()) {
                ss << std::wstring(memberIndentLevel * 4, L' ')
                   << LanguageManager::GetInstance().GetString(
                          L"comment_expanded_base_members_end",
                          L"// --- End expanded base class members ---")
                   << L"\r\n";
            }
            activeBaseClass = member.baseClassName;
            ss << std::wstring(memberIndentLevel * 4, L' ')
               << LanguageManager::GetInstance().GetString(
                      L"comment_expanded_from_base",
                      L"// Expanded from base class: ")
               << activeBaseClass << L"\r\n";
        }

        if (member.isUnionMember) {
            // A later same-group member can appear after ordinary fields in
            // the PDB's declaration order. Emit the whole group at the first
            // occurrence so every member keeps its real shared offset.
            emitUnionGroup(member.unionGroup);
            continue;
        }

        TypeLayoutMember adjusted = member;
        if (adjusted.offsetKnown && offsetBase != 0) {
            adjusted.offset = PDBHeaderGenerator::ResolveOffset(adjusted.offset, offsetBase);
            adjusted.offsetKnown = adjusted.offset >= 0;
        }
        const bool needsLabel = !settings.idaCompatible && adjusted.access != PDB_ACCESS_UNKNOWN &&
            (forceAccessLabels || adjusted.access != defaultAccess);
        if (needsLabel && adjusted.access != currentAccess) {
            AppendAccessLabel(ss, adjusted.access, memberIndentLevel);
            currentAccess = adjusted.access;
        }
        AppendLayoutMemberDeclarationAnnotated(
            ss, adjusted, numberMode, memberIndentLevel + 1, includeOffset,
            settings, 0, spans);
    }
    if (!activeBaseClass.empty()) {
        ss << std::wstring(memberIndentLevel * 4, L' ')
           << LanguageManager::GetInstance().GetString(
                  L"comment_expanded_base_members_end",
                  L"// --- End expanded base class members ---")
           << L"\r\n";
    }
}
void AppendLayoutTypeDeclarations(std::wostringstream& ss,
                                  const std::vector<ClassInfo>& nestedTypes,
                                  const ExportSettings& settings,
                                  NumberDisplayMode numberMode,
                                  int indentLevel,
                                  const ModuleInfo* moduleInfo) {
    if (nestedTypes.empty()) return;
    const std::wstring indent(static_cast<size_t>(indentLevel) * 4, L' ');
    for (const auto& nested : nestedTypes) {
        if (nested.name.empty()) continue;
        // Nested UDTs carry their own member list, which is emitted by the
        // member-collection renderer one level inside the braces. The nested
        // declarations themselves are statements in the enclosing record, so
        // they stay at the enclosing body indentation.
        const std::wstring bodyIndent(static_cast<size_t>(indentLevel) * 4, L' ');
        ss << indent << (nested.isUnion ? L"union " :
                         (nested.isStruct ? L"struct " : L"class "))
           << nested.name;
        if (!nested.baseClasses.empty() && !settings.standaloneHeader) {
            ss << L" : " << BuildBaseList(nested, settings, false);
        }
        ss << L"\r\n" << bodyIndent << L"{\r\n";
        if (!nested.isStruct && !nested.isUnion) ss << bodyIndent << L"public:\r\n";
        const TypeLayoutModel nestedLayout = TypeLayoutModel::Build(
            nested, moduleInfo, false, settings.idaCompatible);
        AppendLayoutTypeDeclarations(ss, nestedLayout.nestedTypes, settings,
                                     numberMode, indentLevel + 1, moduleInfo);
        const AccessType nestedAccess = (nested.isStruct || nested.isUnion)
            ? PDB_ACCESS_PUBLIC : PDB_ACCESS_PRIVATE;
        AppendLayoutMembers(ss, nestedLayout.members, numberMode, indentLevel,
                            true, nestedAccess, settings,
                            !nested.isStruct && !nested.isUnion, 0, true);
        ss << bodyIndent << L"};\r\n";
    }
}

std::wstring BuildBaseList(const ClassInfo& classInfo, const ExportSettings& settings,
                           bool includeAccess) {

    std::wstring result;
    for (size_t i = 0; i < classInfo.baseClasses.size(); ++i) {
        if (i > 0) result += L", ";
        const auto& base = classInfo.baseClasses[i];
        const std::wstring resolvedBaseName = TypeOverrideStore::GetInstance().ResolveName(base.name);
        const std::wstring baseName = settings.flattenNamespaces
            ? PDBHeaderGenerator::FlattenName(resolvedBaseName) : resolvedBaseName;
        if (includeAccess) {
            const std::wstring access = PDBHeaderGenerator::AccessTypeToString(base.access);
            if (!access.empty()) result += access + L" ";
        }
        if (base.inheritanceType == PDB_INHERITANCE_VIRTUAL) result += L"virtual ";
        result += baseName;
    }
    return result;
}
}

bool PDBHeaderGenerator::GenerateClassHeader(const ClassInfo& classInfo,
                                              const std::wstring& filePath,
                                              NumberDisplayMode numberMode,
                                              bool expandBaseClasses,
                                              const ModuleInfo* moduleInfo) {
    ExportSettings settings;
    return GenerateClassHeader(classInfo, filePath, settings, numberMode, expandBaseClasses, moduleInfo);
}

bool PDBHeaderGenerator::GenerateAllHeaders(const ModuleInfo& moduleInfo,
                                             const std::wstring& directoryPath,
                                             NumberDisplayMode numberMode,
                                             bool expandBaseClasses) {
    ExportSettings settings;
    return GenerateAllHeaders(moduleInfo, directoryPath, settings, numberMode, expandBaseClasses);
}

bool PDBHeaderGenerator::GenerateClassHeader(const ClassInfo& classInfo,
                                              const std::wstring& filePath,
                                              const ExportSettings& settings,
                                              NumberDisplayMode numberMode,
                                              bool expandBaseClasses,
                                              const ModuleInfo* moduleInfo) {
    std::wstring overrideDeclaration;
    if (TryRenderOverrideDeclaration(classInfo.name, overrideDeclaration)) {
        std::wostringstream file;
        auto& lang = LanguageManager::GetInstance();
        file << lang.GetString(L"comment_auto_generated",
                               L"// Auto-generated header file") << L"\r\n";
        file << lang.GetString(L"comment_generated_by",
                               L"// Generated by PDBViewer") << L"\r\n\r\n";
        file << L"#pragma once\r\n\r\n";
        file << overrideDeclaration;
        return WriteTextFileUtf8(filePath, file.str());
    }
    std::wostringstream file;
    ExportSettings effectiveSettings = settings;
    effectiveSettings.expandBaseClasses = expandBaseClasses;

    auto& lang = LanguageManager::GetInstance();
    file << lang.GetString(L"comment_auto_generated", L"// Auto-generated header file") << L"\r\n";
    file << lang.GetString(L"comment_generated_by", L"// Generated by PDBViewer") << L"\r\n\r\n";

    TypeLayoutModel layout = TypeLayoutModel::Build(
        classInfo, moduleInfo, expandBaseClasses, settings.idaCompatible);
    layout.templatePlaceholder = settings.templatePlaceholder;
    file << BuildReconstructionBanner(layout);
    file << L"#pragma once\r\n";
    if (settings.idaCompatible) {
        file << L"#include <stdint.h>\r\n#include <stddef.h>\r\n\r\n";
    } else {
        file << L"#include <cstdint>\r\n#include <cstddef>\r\n#include <vector>\r\n#include <list>\r\n#include <memory>\r\n\r\n";
    }

    if (settings.idaCompatible) {
        file << GeneratePureCStructDeclaration(classInfo, effectiveSettings, numberMode, moduleInfo);
    } else if (classInfo.isUnion) {
        file << GenerateUnionDeclaration(classInfo, settings, numberMode, expandBaseClasses, moduleInfo);
    } else if (classInfo.isStruct) {
        file << GenerateStructDeclaration(classInfo, settings, numberMode, expandBaseClasses, moduleInfo);
    } else {
        file << GenerateClassDeclaration(classInfo, settings, numberMode, expandBaseClasses, moduleInfo);
    }
    return WriteTextFileUtf8(filePath, file.str());
}

std::wstring PDBHeaderGenerator::BuildReconstructionBanner(const TypeLayoutModel& layout) {
    auto& lang = LanguageManager::GetInstance();
    std::wostringstream ss;
    ss << lang.GetString(L"comment_reconstruction_grade", L"// Reconstruction grade: ")
       << TypeLayoutModel::GradeName(layout.grade) << L"\r\n";

    if (!layout.issues.empty()) {
        ss << lang.GetString(L"comment_reconstruction_notes",
                             L"// Reconstruction notes:") << L"\r\n";
        for (const auto& issue : layout.issues) {
            const std::wstring label = lang.GetString(
                std::wstring(L"comment_issue_") + issue.code, issue.code);
            ss << L"// - " << label;
            if (!issue.detail.empty()) {
                ss << L": " << issue.detail;
            }
            ss << L"\r\n";
        }
    }

    if (layout.grade == ReconstructionGrade::Partial ||
        layout.grade == ReconstructionGrade::LayoutOnly ||
        layout.grade == ReconstructionGrade::Unresolved) {
        std::wstring placeholderHint = lang.GetString(
            L"comment_template_placeholder_hint",
            L"// Template and unresolved parameters are marked with /* template-param */.");
        // Keep the localized sentence but substitute the configured placeholder
        // so a custom spelling is what the banner actually documents. The
        // historical default is embedded in the catalog string; replace it when
        // the operator chose something else.
        const std::wstring defaultPlaceholder = L"/* template-param */";
        if (layout.templatePlaceholder != defaultPlaceholder) {
            const size_t pos = placeholderHint.find(defaultPlaceholder);
            if (pos != std::wstring::npos) {
                placeholderHint.replace(pos, defaultPlaceholder.size(),
                                        layout.templatePlaceholder);
            }
        }
        ss << placeholderHint << L"\r\n";
        ss << lang.GetString(L"comment_template_source_level_hint",
                             L"// PDBs contain instantiated types, not source-level template parameters.")
           << L"\r\n";
    }
    ss << L"\r\n";
    return ss.str();
}

namespace {
std::vector<ClassInfo> OrderCppRecords(const ModuleInfo& moduleInfo) {
    std::vector<ClassInfo> all;
    all.reserve(moduleInfo.classes.size() + moduleInfo.structs.size() + moduleInfo.unions.size());
    all.insert(all.end(), moduleInfo.classes.begin(), moduleInfo.classes.end());
    all.insert(all.end(), moduleInfo.structs.begin(), moduleInfo.structs.end());
    all.insert(all.end(), moduleInfo.unions.begin(), moduleInfo.unions.end());
    std::unordered_map<std::wstring, size_t> byName;
    for (size_t i = 0; i < all.size(); ++i) byName.emplace(all[i].name, i);
    std::vector<ClassInfo> ordered;
    std::vector<uint8_t> state(all.size(), 0);
    std::function<void(size_t)> visit = [&](size_t index) {
        if (state[index] == 2) return;
        if (state[index] == 1) return;
        state[index] = 1;
        for (const auto& base : all[index].baseClasses) {
            auto it = byName.find(base.name);
            if (it != byName.end()) visit(it->second);
        }
        state[index] = 2;
        ordered.push_back(all[index]);
    };
    for (size_t i = 0; i < all.size(); ++i) visit(i);
    return ordered;
}
}

bool PDBHeaderGenerator::GenerateFullHeader(const ModuleInfo& moduleInfo,
                                             const std::wstring& filePath,
                                             const ExportSettings& settings,
                                             NumberDisplayMode numberMode,
                                             bool expandBaseClasses) {
    std::wostringstream file;
    ExportSettings fullSettings = settings;
    fullSettings.flattenNamespaces = true;
    fullSettings.expandAnonymousAggregates = false;
    fullSettings.expandBaseClasses = expandBaseClasses;
    fullSettings.standaloneHeader = true;
    ExportSettings memberSettings = fullSettings;
    memberSettings.idaCompatible = true;
    memberSettings.expandBaseClasses = expandBaseClasses;
    file << L"// Generated full-module header\r\n#pragma once\r\n";
    if (fullSettings.idaCompatible) {
        file << L"#include <stdint.h>\r\n#include <stddef.h>\r\n\r\n";
    } else {
        file << L"#include <cstdint>\r\n#include <cstddef>\r\n#include <vector>\r\n#include <list>\r\n#include <map>\r\n#include <string>\r\n#include <memory>\r\n\r\n";
    }
    std::set<std::wstring> emittedNames;
    // Forward-declare every emitted record so member pointers can reference
    // types defined later in the complete module header.
    auto declareForward = [&](const std::vector<ClassInfo>& types, const wchar_t* keyword) {
        for (const auto& type : types) {
            const std::wstring name = FlattenName(type.name);
            if (name.empty() || type.name.find(L"<") != std::wstring::npos ||
                name.find(L"std__") == 0 || name.find(L"vc_attributes") != std::wstring::npos ||
                name.find(L"unnamed") != std::wstring::npos || !emittedNames.insert(name).second) continue;
            file << keyword << L" " << name << L";\r\n";
        }
    };
    if (!fullSettings.idaCompatible) {
        declareForward(moduleInfo.classes, L"class");
        declareForward(moduleInfo.structs, L"struct");
        declareForward(moduleInfo.unions, L"union");
        emittedNames.clear();
    }
    for (const auto& enm : moduleInfo.enums) {
        const std::wstring enumName = FlattenName(enm.name);
        if (enm.name.find(L"std::") != std::wstring::npos || enm.name.find(L"<") != std::wstring::npos ||
            enumName.find(L"vc_attributes") != std::wstring::npos ||
            enumName.find(L"unnamed") != std::wstring::npos ||
            !emittedNames.insert(enumName).second) continue;
        if (fullSettings.idaCompatible) {
            file << L"typedef int " << enumName << L";\r\n";
        } else {
            file << L"enum " << enumName << L" {\r\n";
            for (const auto& value : enm.values) {
                file << L"    " << FlattenName(value.name) << L" = " << value.value << L",\r\n";
            }
            file << L"};\r\n";
        }
    }
    const std::vector<ClassInfo> orderedTypes = OrderCppRecords(moduleInfo);
    auto emit = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            const std::wstring typeName = FlattenName(type.name);
            if (typeName.empty() || type.name.find(L"std::") != std::wstring::npos ||
                type.name.find(L"<") != std::wstring::npos || type.name.find(L"::") == 0 ||
                typeName.find(L"std__") == 0 ||
                typeName.find(L"vc_attributes") != std::wstring::npos ||
                type.name == L"_iobuf" || type.name == L"lconv" || type.name == L"tm" ||
                type.name == L"_exception" || type.name == L"_complex" ||
                type.name.find(L"<") != std::wstring::npos ||
                typeName.find(L"unnamed") != std::wstring::npos ||
                typeName.find(L"_iterator") != std::wstring::npos ||
                typeName.find(L"_const_iterator") != std::wstring::npos ||
                !emittedNames.insert(typeName).second) continue;
            TypeLayoutModel layout = TypeLayoutModel::Build(type, &moduleInfo,
                expandBaseClasses, true);
            file << BuildReconstructionBanner(layout);
            if (fullSettings.idaCompatible) {
                file << GeneratePureCStructDeclaration(type, memberSettings, numberMode, &moduleInfo);
            } else if (type.isUnion) {
                file << GenerateUnionDeclaration(type, fullSettings, numberMode, expandBaseClasses, &moduleInfo);
            } else if (type.isStruct) {
                file << GenerateStructDeclaration(type, fullSettings, numberMode, expandBaseClasses, &moduleInfo);
            } else {
                file << GenerateClassDeclaration(type, fullSettings, numberMode, expandBaseClasses, &moduleInfo);
            }
            file << L"\r\n";
        }
    };
    if (fullSettings.idaCompatible) {
        emit(moduleInfo.classes);
        emit(moduleInfo.structs);
        emit(moduleInfo.unions);
    } else {
        emit(orderedTypes);
    }
    return WriteTextFileUtf8(filePath, file.str());
}

bool PDBHeaderGenerator::GenerateAllHeaders(const ModuleInfo& moduleInfo,
                                             const std::wstring& directoryPath,
                                             const ExportSettings& settings,
                                             NumberDisplayMode numberMode,
                                             bool expandBaseClasses) {
    // Leave space for the extension, collision counter and atomic-write suffix.
    const DWORD pathLength = GetFullPathNameW(directoryPath.c_str(), 0, nullptr, nullptr);
    if (!pathLength || pathLength + 48 >= MAX_PATH) return false;
    const size_t limit = (std::min)(size_t(160), size_t(MAX_PATH - pathLength - 48));
    std::set<std::wstring> files;
    bool success = true;
    auto exportGroup = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            // File names are sanitized for the filesystem; instantiated
            // templates still keep their readable display spelling.
            const std::wstring displayName = ProcessDeclarationName(type.name, settings);
            std::wstring stem = EscapeForHeader(displayName).substr(0, limit);
            for (auto& c : stem) if (c < 32 || wcschr(L"\\/?\"|.", c)) c = L'_';
            if (stem.empty()) stem = L"unnamed";
            std::wstring key = stem;
            CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
            if (key == L"con" || key == L"prn" || key == L"aux" || key == L"nul" ||
                (key.size() == 4 && (key.substr(0, 3) == L"com" || key.substr(0, 3) == L"lpt") &&
                 iswdigit(key.back()))) {
                stem.insert(0, L"_");
                key.insert(0, L"_");
            }
            std::wstring suffix;
            for (size_t n = 2; !files.insert(key + suffix).second; ++n)
                suffix = L"_" + std::to_wstring(n);
            const std::wstring filePath = directoryPath + L"\\" + stem + suffix + L".h";
            success = GenerateClassHeader(type, filePath, settings, numberMode,
                                          expandBaseClasses, &moduleInfo) && success;
        }
    };
    exportGroup(moduleInfo.classes);
    exportGroup(moduleInfo.structs);
    exportGroup(moduleInfo.unions);
    return success;
}

std::wstring PDBHeaderGenerator::GenerateClassDeclaration(const ClassInfo& classInfo,
                                                           NumberDisplayMode numberMode,
                                                           bool expandBaseClasses,
                                                           const ModuleInfo* moduleInfo) {
    ExportSettings settings;
    return GenerateClassDeclaration(classInfo, settings, numberMode, expandBaseClasses, moduleInfo);
}

std::wstring PDBHeaderGenerator::GenerateStructDeclaration(const ClassInfo& structInfo,
                                                            NumberDisplayMode numberMode,
                                                            bool expandBaseClasses,
                                                            const ModuleInfo* moduleInfo) {
    ExportSettings settings;
    return GenerateStructDeclaration(structInfo, settings, numberMode, expandBaseClasses, moduleInfo);
}

std::wstring PDBHeaderGenerator::GenerateUnionDeclaration(const ClassInfo& unionInfo,
                                                           NumberDisplayMode numberMode,
                                                           bool expandBaseClasses,
                                                           const ModuleInfo* moduleInfo) {
    ExportSettings settings;
    return GenerateUnionDeclaration(unionInfo, settings, numberMode, expandBaseClasses, moduleInfo);
}

std::wstring PDBHeaderGenerator::GenerateEnumDeclaration(const EnumInfo& enumInfo,
                                                          NumberDisplayMode numberMode) {
    ExportSettings settings;
    return GenerateEnumDeclaration(enumInfo, settings, numberMode);
}

std::wstring PDBHeaderGenerator::GeneratePureCStructDeclaration(
    const ClassInfo& classInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, const ModuleInfo* moduleInfo) {
    std::wostringstream ss;
    const std::wstring className = ProcessDeclarationName(classInfo.name, settings);

    // The structured model already knows how to flatten base classes for a C
    // layout, reconstruct missing offsets, and record what had to be inferred.
    // Rendering from that model keeps the pure-C path from drifting away from
    // the grade and issue data shown everywhere else.
    const TypeLayoutModel layout = TypeLayoutModel::Build(
        classInfo, moduleInfo, settings.expandBaseClasses, true);
    std::vector<TypeLayoutMember> instanceMembers;
    instanceMembers.reserve(layout.members.size());
    for (const auto& member : layout.members) {
        if (member.isStatic) continue;
        instanceMembers.push_back(member);
    }

    ss << (classInfo.isUnion ? L"union " : L"struct ") << className << L"\r\n{\r\n";
    // Pure-C output still goes through the layout renderer so a flattened
    // anonymous union is regrouped instead of emitted as sequential same-offset
    // fields.
    AppendLayoutMembers(ss, instanceMembers, numberMode, 0, true,
                        PDB_ACCESS_PUBLIC, settings, false, 0);
    ss << L"};\r\n";
    return ss.str();
}

bool PDBHeaderGenerator::GenerateEnumsHeader(const ModuleInfo& moduleInfo,
                                              const std::wstring& filePath,
                                              const ExportSettings& settings,
                                              NumberDisplayMode numberMode,
                                              bool expandBaseClasses) {
    std::wostringstream file;

    auto& lang = LanguageManager::GetInstance();
    file << lang.GetString(L"comment_auto_generated_all",
                           L"// Auto-generated header file with all classes/structs/unions") << L"\r\n";
    file << lang.GetString(L"comment_generated_by", L"// Generated by PDBViewer") << L"\r\n\r\n";
    file << L"#pragma once\r\n\r\n";

    std::set<std::wstring> exportedNames;

    // The setting only controls the combined export. Callers that explicitly
    // ask for enums (the CLI "-e enums" path) flip includeEnumsInEnumsH on a
    // settings copy, so this function no longer needs to gate the loop.
    if (settings.includeEnumsInEnumsH) {
        for (const auto& enumInfo : moduleInfo.enums) {
            const std::wstring enumName = settings.flattenNamespaces
                ? FlattenName(enumInfo.name) : EscapeForHeader(enumInfo.name);
            if (exportedNames.insert(enumName).second) {
                file << GenerateEnumDeclaration(enumInfo, settings, numberMode) << L"\r\n\r\n";
            }
        }
    }

    auto exportTypes = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            const std::wstring typeName = settings.flattenNamespaces
                ? FlattenName(type.name) : EscapeForHeader(type.name);
            if (!exportedNames.insert(typeName).second) continue;
            TypeLayoutModel layout = TypeLayoutModel::Build(
                type, &moduleInfo, expandBaseClasses, settings.idaCompatible);
            layout.templatePlaceholder = settings.templatePlaceholder;
            file << BuildReconstructionBanner(layout);
            if (settings.idaCompatible) {
                file << GeneratePureCStructDeclaration(type, settings, numberMode, &moduleInfo);
            } else if (type.isUnion) {
                file << GenerateUnionDeclaration(type, settings, numberMode, expandBaseClasses, &moduleInfo);
            } else if (type.isStruct) {
                file << GenerateStructDeclaration(type, settings, numberMode, expandBaseClasses, &moduleInfo);
            } else {
                file << GenerateClassDeclaration(type, settings, numberMode, expandBaseClasses, &moduleInfo);
            }
            file << L"\r\n\r\n";
        }
    };
    exportTypes(moduleInfo.classes);
    exportTypes(moduleInfo.structs);
    exportTypes(moduleInfo.unions);
    return WriteTextFileUtf8(filePath, file.str());
}

bool PDBHeaderGenerator::GenerateExplicitEnumsHeader(
    const ModuleInfo& moduleInfo, const std::wstring& filePath,
    const ExportSettings& settings, NumberDisplayMode numberMode,
    bool expandBaseClasses) {
    ExportSettings explicitSettings = settings;
    explicitSettings.includeEnumsInEnumsH = true;
    return GenerateEnumsHeader(moduleInfo, filePath, explicitSettings, numberMode,
                               expandBaseClasses);
}

bool PDBHeaderGenerator::WriteTextFileUtf8(const std::wstring& filePath,
                                           const std::wstring& content) {
    if (filePath.empty()) return false;
    std::wstring logicalPath = filePath;
    for (auto& ch : logicalPath) {
        if (ch == L'/') ch = L'\\';
    }
    const int required = WideCharToMultiByte(CP_UTF8, 0, content.c_str(),
                                             static_cast<int>(content.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (required <= 0) return content.empty();
    std::string bytes(static_cast<size_t>(required), '\0');
    WideCharToMultiByte(CP_UTF8, 0, content.c_str(),
                        static_cast<int>(content.size()),
                        bytes.data(), required, nullptr, nullptr);

    // Write to a sibling temp file and swap it into place so concurrent
    // readers (including CLI-driven golden tests and a GUI that refreshes on a
    // worker thread) never observe a half-written header.
    // Keep the temp suffix out of the final component the callers scan for.
    // The golden suite looks for "*.h"; a transient "*.h.tmp<pid>-<ticks>"
    // name still matches "GoldenTemplate*" and produced intermittent read
    // races while the rename was in flight.
    const std::wstring tempPath = logicalPath + L".tmp-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64());
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) {
            out.close();
            DeleteFileW(tempPath.c_str());
            return false;
        }
    }
    if (!MoveFileExW(tempPath.c_str(), logicalPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    return true;
}

std::wstring PDBHeaderGenerator::FormatNumber(ULONGLONG value, NumberDisplayMode mode) {
    std::wostringstream ss;
    switch (mode) {
    case NUMBER_HEX:
        ss << L"0x" << std::hex << value;
        break;
    case NUMBER_DEC:
        ss << std::dec << value;
        break;
    case NUMBER_BOTH:
        ss << L"0x" << std::hex << value << L" (" << std::dec << value << L")";
        break;
    }
    return ss.str();
}

LONG PDBHeaderGenerator::ResolveOffset(LONG offset, LONG baseOffset) {
    if (offset < 0 || baseOffset < 0) return -1;
    const LONGLONG resolved = static_cast<LONGLONG>(offset) + baseOffset;
    if (resolved < 0 || resolved > MAXLONG) return -1;
    return static_cast<LONG>(resolved);
}

std::wstring PDBHeaderGenerator::FormatOffset(LONG offset, NumberDisplayMode mode, bool reconstructed) {
    if (offset < 0) {
        return LanguageManager::GetInstance().GetString(L"comment_na", L"N/A");
    }
    return FormatNumber(static_cast<ULONGLONG>(offset), mode) +
        (reconstructed
             ? LanguageManager::GetInstance().GetString(
                   L"comment_offset_reconstructed", L" (reconstructed)")
             : L"");
}

void PDBHeaderGenerator::CollectAllMembersFromOffsetZero(
    const ClassInfo& classInfo, const ModuleInfo* moduleInfo,
    const std::wstring& sourceBaseName,
    std::vector<MemberVariableInfo>& out) {
    std::set<std::pair<const ClassInfo*, LONG>> active;
    std::function<void(const ClassInfo&, LONG, const std::wstring&, int)> collect =
        [&](const ClassInfo& current, LONG currentOffset,
            const std::wstring& currentBaseName, int depth) {
            if (depth > 32 || !active.insert({&current, currentOffset}).second) return;
            for (const auto& base : current.baseClasses) {
                if (base.inheritanceType == PDB_INHERITANCE_VIRTUAL) continue;
                const ClassInfo* baseClass = moduleInfo
                    ? FindClassInfo(base.name, moduleInfo) : nullptr;
                if (!baseClass || base.offset < 0) continue;
                collect(*baseClass, ResolveOffset(base.offset, currentOffset),
                        base.name.empty() ? currentBaseName : base.name, depth + 1);
            }
            RecordView detail(current);
            for (const auto& member : detail.get().members) {
                if (member.isStatic) continue;
                MemberVariableInfo expanded = member;
                expanded.offset = ResolveOffset(member.offset, currentOffset);
                if (!currentBaseName.empty()) {
                    expanded.fromBaseClass = true;
                    expanded.baseClassName = currentBaseName;
                }
                out.push_back(std::move(expanded));
            }
            active.erase({&current, currentOffset});
        };
    collect(classInfo, 0, sourceBaseName, 0);
}

const ClassInfo* PDBHeaderGenerator::FindClassInfo(const std::wstring& className,
                                                    const ModuleInfo* moduleInfo) {
    if (!moduleInfo) return nullptr;
    for (const auto& cls : moduleInfo->classes) if (cls.name == className) return &cls;
    for (const auto& str : moduleInfo->structs) if (str.name == className) return &str;
    for (const auto& uni : moduleInfo->unions) if (uni.name == className) return &uni;
    return nullptr;
}

std::wstring PDBHeaderGenerator::GenerateClassDeclaration(
    const ClassInfo& classInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses, const ModuleInfo* moduleInfo) {
    std::wstring overrideDeclaration;
    if (TryRenderOverrideDeclaration(classInfo.name, overrideDeclaration)) {
        return overrideDeclaration;
    }
    std::wostringstream ss;
    const std::wstring className = ProcessDeclarationName(classInfo.name, settings);
    ss << L"class " << className;
    if (!classInfo.baseClasses.empty() && !settings.standaloneHeader) {
        ss << L" : " << BuildBaseList(classInfo, settings, true);
    } else if (!classInfo.baseClasses.empty() && settings.standaloneHeader && moduleInfo) {
        std::vector<BaseClassInfo> localBases;
        for (const auto& base : classInfo.baseClasses) {
            if (PDBHeaderGenerator::FindClassInfo(base.name, moduleInfo) &&
                base.name.find(L"std::") == std::wstring::npos &&
                base.name.find(L"std__") == std::wstring::npos) localBases.push_back(base);
        }
        if (!localBases.empty()) {
            ClassInfo copy = classInfo;
            copy.baseClasses = std::move(localBases);
            const std::wstring bases = BuildBaseList(copy, settings, true);
            if (!bases.empty()) ss << L" : " << bases;
        }
    }
    ss << L"\r\n{\r\npublic:\r\n";

    {
        const TypeLayoutModel layout = TypeLayoutModel::Build(
            classInfo, moduleInfo, expandBaseClasses, settings.idaCompatible);
        AppendLayoutTypeDeclarations(ss, layout.nestedTypes, settings,
                                     numberMode, 1, moduleInfo);
        AppendLayoutMembers(ss, layout.members, numberMode, 0, true,
                            PDB_ACCESS_PUBLIC, settings, false, 0);
    }
    ss << L"};\r\n";
    return ss.str();
}

std::wstring PDBHeaderGenerator::GenerateStructDeclaration(
    const ClassInfo& structInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses, const ModuleInfo* moduleInfo) {
    std::wostringstream ss;
    const std::wstring structName = ProcessDeclarationName(structInfo.name, settings);
    ss << L"struct " << structName;
    if (!structInfo.baseClasses.empty() && !settings.standaloneHeader) {
        const std::wstring bases = BuildBaseList(structInfo, settings, false);
        if (!bases.empty()) ss << L" : " << bases;
    } else if (!structInfo.baseClasses.empty() && settings.standaloneHeader && moduleInfo) {
        std::vector<BaseClassInfo> localBases;
        for (const auto& base : structInfo.baseClasses) {
            if (PDBHeaderGenerator::FindClassInfo(base.name, moduleInfo) &&
                base.name.find(L"std::") == std::wstring::npos &&
                base.name.find(L"std__") == std::wstring::npos) localBases.push_back(base);
        }
        if (!localBases.empty()) {
            ClassInfo copy = structInfo;
            copy.baseClasses = std::move(localBases);
            const std::wstring bases = BuildBaseList(copy, settings, false);
            if (!bases.empty()) ss << L" : " << bases;
        }
    }
    ss << L"\r\n{\r\n";

    {
        const TypeLayoutModel layout = TypeLayoutModel::Build(
            structInfo, moduleInfo, expandBaseClasses, settings.idaCompatible);
        AppendLayoutTypeDeclarations(ss, layout.nestedTypes, settings,
                                     numberMode, 1, moduleInfo);
        AppendLayoutMembers(ss, layout.members, numberMode, 0, true,
                            PDB_ACCESS_PUBLIC, settings, false, 0);
    }
    ss << L"};\r\n";
    return ss.str();
}

std::wstring PDBHeaderGenerator::GenerateUnionDeclaration(
    const ClassInfo& unionInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses, const ModuleInfo* moduleInfo) {
    UNREFERENCED_PARAMETER(expandBaseClasses);
    std::wstring overrideDeclaration;
    if (TryRenderOverrideDeclaration(unionInfo.name, overrideDeclaration)) {
        return overrideDeclaration;
    }
    std::wostringstream ss;
    const std::wstring unionName = ProcessDeclarationName(unionInfo.name, settings);
    ss << L"union " << unionName << L"\r\n{\r\n";
    {
        // Render from the same structured model the class and struct paths use
        // so nested anonymous aggregates and resolved offsets stay consistent.
        const TypeLayoutModel layout = TypeLayoutModel::Build(
            unionInfo, moduleInfo, false, settings.idaCompatible);
        AppendLayoutTypeDeclarations(ss, layout.nestedTypes, settings,
                                     numberMode, 1, moduleInfo);
        AppendLayoutMembers(ss, layout.members, numberMode, 0, true,
                            PDB_ACCESS_PUBLIC, settings, false, 0);
    }
    ss << L"};\r\n";
    return ss.str();
}

std::wstring PDBHeaderGenerator::AccessTypeToString(AccessType access) {
    switch (access) {
    case PDB_ACCESS_PUBLIC: return L"public";
    case PDB_ACCESS_PROTECTED: return L"protected";
    case PDB_ACCESS_PRIVATE: return L"private";
    default: return L"";
    }
}

std::wstring PDBHeaderGenerator::EscapeForHeader(const std::wstring& str) {
    std::wstring result;
    for (wchar_t c : str) {
        if (c == L' ' || c == L':' || c == L'-' || c == L'<' || c == L'>' ||
            c == L'(' || c == L')' || c == L',') {
            result += L'_';
        } else if (c == L'*') {
            result += L"_ptr";
        } else {
            result += c;
        }
    }
    return result;
}

std::wstring PDBHeaderGenerator::FlattenName(const std::wstring& name) {
    std::wstring result;
    for (wchar_t c : name) {
        if (c == L':' || c == L'<' || c == L'>' || c == L',' || c == L' ' ||
            c == L'(' || c == L')' || c == L'&' || c == L'*' || c == L'-') {
            result += L'_';
        } else {
            result += c;
        }
    }
    return result;
}

std::wstring PDBHeaderGenerator::RenderDeclaration(const TypeRef& type, const std::wstring& name) {
    return RenderDeclarationImpl(type, name, false);
}

namespace {
// Locate a whole-word occurrence of `token` inside `text` starting at `from`,
// returning the range or end() when absent. Used to record the range of a
// token the caller already knows the kind of, without re-classifying text.
bool FindWholeWord(const std::wstring& text, const std::wstring& token,
                   size_t from, size_t& begin, size_t& end) {
    if (token.empty()) return false;
    auto isIdent = [](wchar_t c) {
        return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
               (c >= L'0' && c <= L'9') || c == L'_';
    };
    size_t pos = text.find(token, from);
    while (pos != std::wstring::npos) {
        const size_t stop = pos + token.size();
        const bool left = pos == 0 || !isIdent(text[pos - 1]);
        const bool right = stop >= text.size() || !isIdent(text[stop]);
        if (left && right) {
            begin = pos;
            end = stop;
            return true;
        }
        pos = text.find(token, pos + 1);
    }
    return false;
}

void RecordSpan(std::vector<PDBHeaderGenerator::EmittedSpan>& spans,
                const std::wstring& text, const std::wstring& token,
                SyntaxKind kind, size_t searchFrom = 0) {
    size_t begin = 0;
    size_t end = 0;
    if (FindWholeWord(text, token, searchFrom, begin, end)) {
        spans.push_back({ begin, end, kind });
    }
}

}  // namespace

namespace {
// Render a record declaration while capturing member type ranges where they are
// actually emitted. The class/struct/union keyword and record name are recorded
// from the model directly, so no token is re-found in the finished text.
std::wstring RenderAnnotatedRecord(
    const ClassInfo& record, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses,
    const ModuleInfo* moduleInfo,
    std::vector<PDBHeaderGenerator::EmittedSpan>& spans) {
    std::wstring overrideDeclaration;
    if (PDBHeaderGenerator::TryRenderOverrideDeclaration(
            record.name, overrideDeclaration)) {
        return overrideDeclaration;
    }
    std::wostringstream ss;
    const std::wstring recordName = PDBHeaderGenerator::ProcessDeclarationName(
        record.name, settings);
    const std::wstring recordKeyword = record.isUnion
        ? L"union" : (record.isStruct ? L"struct" : L"class");
    const size_t keywordBegin = ss.str().size();
    ss << recordKeyword << L" " << recordName;
    spans.push_back({ keywordBegin, keywordBegin + recordKeyword.size(),
                      SyntaxKind::Keyword });
    spans.push_back({ ss.str().size() - recordName.size(), ss.str().size(),
                      SyntaxKind::Type });
    if (!record.baseClasses.empty()) {
        ss << L" : ";
        for (size_t i = 0; i < record.baseClasses.size(); ++i) {
            if (i > 0) ss << L", ";
            const auto& base = record.baseClasses[i];
            const std::wstring baseName = base.name;
            ss << (base.inheritanceType == PDB_INHERITANCE_VIRTUAL
                       ? L"virtual " : L"")
               << PDBParser::AccessTypeToString(base.access) << L" ";
            const size_t baseBegin = ss.str().size();
            ss << baseName;
            if (!baseName.empty()) {
                spans.push_back({ baseBegin, baseBegin + baseName.size(),
                                  SyntaxKind::Type });
            }
        }
    }
    ss << L"\r\n{\r\n";

    const TypeLayoutModel layout = TypeLayoutModel::Build(
        record, moduleInfo, expandBaseClasses, settings.idaCompatible);
    // Rebase recorded member spans: they are captured relative to this stream.
    AppendLayoutMembersAnnotated(
        ss, layout.members, numberMode, 0, true,
        record.isStruct || record.isUnion ? PDB_ACCESS_PUBLIC : PDB_ACCESS_PRIVATE,
        settings, record.isStruct || record.isUnion, 0, true, &spans);
    ss << L"};\r\n";
    return ss.str();
}
}  // namespace

std::wstring PDBHeaderGenerator::GenerateStructDeclarationAnnotated(
    const ClassInfo& structInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses,
    const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans) {
    return RenderAnnotatedRecord(structInfo, settings, numberMode,
                                 expandBaseClasses, moduleInfo, spans);
}

std::wstring PDBHeaderGenerator::GenerateClassDeclarationAnnotated(
    const ClassInfo& classInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses,
    const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans) {
    return RenderAnnotatedRecord(classInfo, settings, numberMode,
                                 expandBaseClasses, moduleInfo, spans);
}

std::wstring PDBHeaderGenerator::GenerateUnionDeclarationAnnotated(
    const ClassInfo& unionInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses,
    const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans) {
    return RenderAnnotatedRecord(unionInfo, settings, numberMode,
                                 expandBaseClasses, moduleInfo, spans);
}

namespace {
// Records every whole-word occurrence of a model-known name as a span. Used for
// the banner, virtual-function table, and additional-information block, where
// the text mentions record/type/function names outside the declaration body.
void RecordWholeWordOccurrences(const std::wstring& text,
                                const std::wstring& token,
                                SyntaxKind kind, size_t searchFrom,
                                std::vector<PDBHeaderGenerator::EmittedSpan>& spans) {
    if (token.empty()) return;
    size_t pos = searchFrom;
    while (true) {
        size_t begin = 0;
        size_t end = 0;
        if (!FindWholeWord(text, token, pos, begin, end)) break;
        spans.push_back({ begin, end, kind });
        pos = end;
    }
}

void RecordCommentLines(const std::wstring& text, size_t begin, size_t end,
                        std::vector<PDBHeaderGenerator::EmittedSpan>& spans) {
    size_t pos = begin;
    while (pos < end) {
        const size_t lineEnd = text.find(L'\n', pos);
        const size_t stop = lineEnd == std::wstring::npos ? end
                            : (std::min)(lineEnd + 1, end);
        size_t content = pos;
        while (content < stop && (text[content] == L' ' || text[content] == L'\t' ||
                                  text[content] == L'\r' || text[content] == L'\n')) {
            ++content;
        }
        if (content + 1 < stop && text[content] == L'/' && text[content + 1] == L'/') {
            size_t commentEnd = stop;
            while (commentEnd > content &&
                   (text[commentEnd - 1] == L'\r' || text[commentEnd - 1] == L'\n')) {
                --commentEnd;
            }
            spans.push_back({ content, commentEnd, SyntaxKind::Comment });
        }
        if (lineEnd == std::wstring::npos) break;
        pos = lineEnd + 1;
    }
}
}  // namespace

std::wstring PDBHeaderGenerator::GenerateClassHeaderViewDocument(
    const ClassInfo& classInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, bool expandBaseClasses,
    const ModuleInfo* moduleInfo, std::vector<EmittedSpan>& spans) {
    auto& lang = LanguageManager::GetInstance();
    std::wostringstream ss;

    // Reconstruction banner. Comments are located from their emitted ranges;
    // record, base, and function names inside them stay model-classified below.
    TypeLayoutModel layout = TypeLayoutModel::Build(
        classInfo, moduleInfo, expandBaseClasses, settings.idaCompatible);
    layout.templatePlaceholder = settings.templatePlaceholder;
    ss << lang.GetString(L"comment_auto_generated_class",
                         L"// Auto-generated class/struct definition") << L"\r\n";
    const size_t bannerBegin = ss.str().size();
    ss << BuildReconstructionBanner(layout);
    const size_t bannerEnd = ss.str().size();
    RecordCommentLines(ss.str(), bannerBegin, bannerEnd, spans);

    // Declaration body: model-anchored spans come from the annotated generator.
    const size_t declarationBegin = ss.str().size();
    const size_t declarationSpanBegin = spans.size();
    std::wstring declarationText;
    if (classInfo.isUnion) {
        declarationText = GenerateUnionDeclarationAnnotated(
            classInfo, settings, numberMode, expandBaseClasses, moduleInfo,
            spans);
    } else if (classInfo.isStruct) {
        declarationText = GenerateStructDeclarationAnnotated(
            classInfo, settings, numberMode, expandBaseClasses, moduleInfo,
            spans);
    } else {
        declarationText = GenerateClassDeclarationAnnotated(
            classInfo, settings, numberMode, expandBaseClasses, moduleInfo,
            spans);
    }
    // Spans appended by the annotated generators are relative to the
    // declaration text; rebase them onto the document stream.
    if (declarationBegin != 0) {
        // Only spans emitted by the declaration generator are relative to the
        // declaration buffer. Earlier spans belong to the already-built banner
        // and are already document-relative. Rebasing the whole vector shifted
        // the banner and corrupted every later highlight range.
        for (size_t i = declarationSpanBegin; i < spans.size(); ++i) {
            spans[i].begin += declarationBegin;
            spans[i].end += declarationBegin;
        }
    }
    ss << declarationText;

    // Virtual-function table.
    if (!classInfo.virtualFunctions.empty()) {
        ss << L"\r\n"
           << lang.GetString(L"comment_virtual_function_table",
                             L"// Virtual Function Table:")
           << L"\r\n";
        ss << lang.GetString(L"comment_rule",
                             L"//=======================================")
           << L"\r\n";
        for (size_t i = 0; i < classInfo.virtualFunctions.size(); ++i) {
            const auto& vfunc = classInfo.virtualFunctions[i];
            const size_t slotCommentBegin = ss.str().size();
            ss << lang.GetString(L"comment_vtable_slot_prefix", L"// [slot ")
               << vfunc.vtableIndex << L"] ";
            spans.push_back({ slotCommentBegin, ss.str().size(),
                              SyntaxKind::Comment });
            const std::wstring& returnType = vfunc.returnType;
            const size_t returnBegin = ss.str().size();
            ss << returnType;
            if (!returnType.empty()) {
                spans.push_back({ returnBegin, returnBegin + returnType.size(),
                                  SyntaxKind::Type });
            }
            ss << L" ";
            const size_t functionBegin = ss.str().size();
            ss << vfunc.name;
            if (!vfunc.name.empty()) {
                spans.push_back({ functionBegin, functionBegin + vfunc.name.size(),
                                  SyntaxKind::Function });
            }
            ss << L"(";
            for (size_t j = 0; j < vfunc.parameters.size(); ++j) {
                if (j > 0) ss << L", ";
                const std::wstring& paramType = vfunc.parameters[j].type;
                const size_t paramTypeBegin = ss.str().size();
                ss << paramType;
                if (!paramType.empty()) {
                    spans.push_back({ paramTypeBegin, paramTypeBegin + paramType.size(),
                                      SyntaxKind::Type });
                }
                if (!vfunc.parameters[j].name.empty()) {
                    ss << L" ";
                    const size_t paramNameBegin = ss.str().size();
                    ss << vfunc.parameters[j].name;
                    spans.push_back({ paramNameBegin,
                                      paramNameBegin + vfunc.parameters[j].name.size(),
                                      SyntaxKind::Identifier });
                }
            }
            ss << L")";
            if (vfunc.rva != 0) {
                ss << L" " << lang.GetString(L"comment_rva", L"// RVA: ")
                   << L"0x" << std::hex << vfunc.rva << std::dec;
            }
            if (vfunc.virtualAddress != 0) {
                if (vfunc.rva != 0) ss << L", ";
                ss << L" " << lang.GetString(L"comment_va", L"VA: ")
                   << L"0x" << std::hex << vfunc.virtualAddress << std::dec;
            }
            ss << L"\r\n";
        }
        ss << lang.GetString(L"comment_rule",
                             L"//=======================================")
           << L"\r\n";
    }

    // Additional-information block.
    const size_t infoBegin = ss.str().size();
    ss << L"\r\n"
       << lang.GetString(L"comment_additional_info", L"// Additional Information:")
       << L"\r\n";
    ss << lang.GetString(L"comment_size", L"// Size: ")
       << FormatNumber(classInfo.size, numberMode)
       << lang.GetString(L"comment_bytes", L" bytes") << L"\r\n";
    ss << lang.GetString(L"comment_member_count", L"// Member count: ")
       << classInfo.MemberCount() << L"\r\n";
    ss << lang.GetString(L"comment_virtual_function_count",
                         L"// Virtual function count: ")
       << classInfo.virtualFunctions.size() << L"\r\n";
    if (!classInfo.baseClasses.empty()) {
        ss << lang.GetString(L"comment_base_classes", L"// Base classes: ");
        for (size_t i = 0; i < classInfo.baseClasses.size(); ++i) {
            if (i > 0) ss << L", ";
            ss << classInfo.baseClasses[i].name;
        }
        ss << L"\r\n";
    }
    const size_t infoEnd = ss.str().size();
    RecordCommentLines(ss.str(), infoBegin, infoEnd, spans);

    // Mark the record name and base names wherever they appear in the
    // banner/info commentary so the summary lines stay type-colored.
    const std::wstring recordName = ProcessDeclarationName(classInfo.name, settings);
    RecordWholeWordOccurrences(ss.str(), recordName, SyntaxKind::Type,
                               infoBegin, spans);
    for (const auto& base : classInfo.baseClasses) {
        RecordWholeWordOccurrences(ss.str(), base.name, SyntaxKind::Type,
                                   infoBegin, spans);
    }

    return ss.str();
}

std::wstring PDBHeaderGenerator::RenderDeclaration(const TypeRef& type, const std::wstring& name,
                                                   bool annotateUnresolved) {
    return RenderDeclarationImpl(type, name, annotateUnresolved);
}

std::wstring PDBHeaderGenerator::RenderDeclaration(
    const TypeRef& type, const std::wstring& name, const ExportSettings& settings) {
    return RenderDeclarationImpl(type, name, settings.annotateTemplateParameters,
                                 settings.templatePlaceholder);
}

bool PDBHeaderGenerator::TryRenderOverrideDeclaration(
    const std::wstring& originalName, std::wstring& declaration) {
    const TypeOverride overrideEntry =
        TypeOverrideStore::GetInstance().Resolve(originalName);
    if (overrideEntry.declaration.empty()) return false;
    declaration = overrideEntry.declaration;
    if (!declaration.empty() && declaration.back() != L'\n' &&
        declaration.back() != L'\r') {
        declaration += L"\r\n";
    }
    return true;
}

std::wstring PDBHeaderGenerator::ProcessTypeName(const std::wstring& name,
                                                 const ExportSettings& settings) {
    std::wstring result = TypeOverrideStore::GetInstance().ResolveName(name);
    result = settings.flattenNamespaces ? FlattenName(result) : result;
    return settings.removeVoidParams ? RemoveVoidParams(result) : result;
}

std::wstring PDBHeaderGenerator::ProcessDeclarationName(
    const std::wstring& name, const ExportSettings& settings) {
    // Instantiated templates and namespaced types are more useful to readers in
    // their original spelling. Only flatten when the caller explicitly asked
    // for flattened namespaces, and even then keep a leading comment that
    // records the true PDB identity.
    const std::wstring resolved = TypeOverrideStore::GetInstance().ResolveName(name);
    if (!settings.flattenNamespaces) return resolved;
    const bool templateName =
        name.find(L'<') != std::wstring::npos && name.find(L'>') != std::wstring::npos;
    std::wstring flattened = FlattenName(resolved);
    if (templateName) {
        return resolved;
    }
    return flattened;
}
std::wstring PDBHeaderGenerator::RemoveVoidParams(const std::wstring& signature) {
    std::wstring result = signature;
    size_t pos = 0;
    while ((pos = result.find(L"(void)", pos)) != std::wstring::npos) {
        result.replace(pos, 6, L"()");
        pos += 2;
    }
    return result;
}

std::wstring PDBHeaderGenerator::GenerateEnumDeclaration(const EnumInfo& enumInfo,
                                                          const ExportSettings& settings,
                                                          NumberDisplayMode numberMode) {
    std::wstring overrideDeclaration;
    if (TryRenderOverrideDeclaration(enumInfo.name, overrideDeclaration)) {
        return overrideDeclaration;
    }
    std::wostringstream ss;
    const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enumInfo);
    auto& lang = LanguageManager::GetInstance();
    ss << lang.GetString(L"comment_reconstruction_grade", L"// Reconstruction grade: ")
       << TypeLayoutModel::GradeName(enumLayout.grade) << L"\r\n";
    if (!enumLayout.issues.empty()) {
        ss << lang.GetString(L"comment_reconstruction_notes", L"// Reconstruction notes:") << L"\r\n";
        for (const auto& issue : enumLayout.issues) {
            const std::wstring label = lang.GetString(std::wstring(L"comment_issue_") + issue.code, issue.code);
            ss << L"// - " << label;
            if (!issue.detail.empty()) ss << L": " << issue.detail;
            ss << L"\r\n";
        }
    }
    ss << L"\r\n";
    const std::wstring enumName = settings.flattenNamespaces
        ? FlattenName(enumInfo.name) : enumInfo.name;
    ss << L"enum " << enumName;
    if (!enumInfo.underlyingType.empty()) ss << L" : " << enumInfo.underlyingType;
    ss << L"\r\n{\r\n";
    for (size_t i = 0; i < enumInfo.values.size(); ++i) {
        ss << L"    " << enumInfo.values[i].name << L" = "
           << FormatNumber(static_cast<ULONGLONG>(enumInfo.values[i].value), numberMode);
        if (i + 1 < enumInfo.values.size()) ss << L",";
        ss << L"\r\n";
    }
    ss << L"};\r\n";
    return ss.str();
}

namespace {
// Collect the type name spellings a TypeRef contributes, including template
// base names and the scoped tail, so the function/global views can classify
// each one where it is emitted.
void CollectTypeRefNames(const TypeRef& type, std::vector<std::wstring>& names) {
    if (!type.name.empty()) {
        names.push_back(type.name);
        const size_t templatePos = type.name.find(L'<');
        if (templatePos != std::wstring::npos && templatePos > 0) {
            names.push_back(type.name.substr(0, templatePos));
        }
        const size_t scopePos = type.name.rfind(L"::");
        if (scopePos != std::wstring::npos && scopePos + 2 < type.name.size()) {
            names.push_back(type.name.substr(scopePos + 2));
        }
    }
    if (type.child) CollectTypeRefNames(*type.child, names);
    for (const auto& parameter : type.functionParameters) {
        CollectTypeRefNames(parameter, names);
    }
}
}  // namespace

std::wstring PDBHeaderGenerator::GenerateEnumHeaderViewDocument(
    const EnumInfo& enumInfo, const ExportSettings& settings,
    NumberDisplayMode numberMode, std::vector<EmittedSpan>& spans) {
    auto& lang = LanguageManager::GetInstance();
    std::wostringstream ss;
    ss << lang.GetString(L"comment_auto_generated_enum",
                         L"// Auto-generated enum definition")
       << L"\r\n\r\n";

    std::wstring overrideDeclaration;
    if (TryRenderOverrideDeclaration(enumInfo.name, overrideDeclaration)) {
        ss << overrideDeclaration;
        RecordCommentLines(ss.str(), 0, ss.str().size(), spans);
        return ss.str();
    }

    const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enumInfo);
    const size_t gradeBegin = ss.str().size();
    ss << lang.GetString(L"comment_reconstruction_grade",
                         L"// Reconstruction grade: ")
       << TypeLayoutModel::GradeName(enumLayout.grade) << L"\r\n";
    if (!enumLayout.issues.empty()) {
        ss << lang.GetString(L"comment_reconstruction_notes",
                             L"// Reconstruction notes:")
           << L"\r\n";
        for (const auto& issue : enumLayout.issues) {
            const std::wstring label = lang.GetString(
                std::wstring(L"comment_issue_") + issue.code, issue.code);
            ss << L"// - " << label;
            if (!issue.detail.empty()) ss << L": " << issue.detail;
            ss << L"\r\n";
        }
    }
    ss << L"\r\n";
    RecordCommentLines(ss.str(), gradeBegin, ss.str().size(), spans);

    const std::wstring enumName = settings.flattenNamespaces
        ? FlattenName(enumInfo.name) : enumInfo.name;
    ss << L"enum ";
    const size_t enumNameBegin = ss.str().size();
    ss << enumName;
    if (!enumName.empty()) {
        spans.push_back({ enumNameBegin, enumNameBegin + enumName.size(),
                          SyntaxKind::Type });
    }
    if (!enumInfo.underlyingType.empty()) {
        ss << L" : ";
        const size_t underlyingBegin = ss.str().size();
        ss << enumInfo.underlyingType;
        spans.push_back({ underlyingBegin,
                          underlyingBegin + enumInfo.underlyingType.size(),
                          SyntaxKind::Type });
    }
    ss << L"\r\n{\r\n";
    for (size_t i = 0; i < enumInfo.values.size(); ++i) {
        ss << L"    ";
        const size_t valueBegin = ss.str().size();
        ss << enumInfo.values[i].name;
        if (!enumInfo.values[i].name.empty()) {
            spans.push_back({ valueBegin,
                              valueBegin + enumInfo.values[i].name.size(),
                              SyntaxKind::Identifier });
        }
        ss << L" = ";
        const size_t literalBegin = ss.str().size();
        const std::wstring literal = FormatNumber(
            static_cast<ULONGLONG>(enumInfo.values[i].value), numberMode);
        ss << literal;
        spans.push_back({ literalBegin, literalBegin + literal.size(),
                          SyntaxKind::Literal });
        if (i + 1 < enumInfo.values.size()) ss << L",";
        ss << L"\r\n";
    }
    ss << L"};\r\n";

    const size_t infoBegin = ss.str().size();
    ss << L"\r\n"
       << lang.GetString(L"comment_additional_info", L"// Additional Information:")
       << L"\r\n";
    ss << lang.GetString(L"comment_underlying_type", L"// Underlying type: ");
    const std::wstring underlyingDisplay =
        enumInfo.underlyingType.empty() ? L"int" : enumInfo.underlyingType;
    const size_t underlyingInfoBegin = ss.str().size();
    ss << underlyingDisplay << L"\r\n";
    if (!underlyingDisplay.empty()) {
        spans.push_back({ underlyingInfoBegin,
                          underlyingInfoBegin + underlyingDisplay.size(),
                          SyntaxKind::Type });
    }
    ss << lang.GetString(L"comment_value_count", L"// Value count: ")
       << enumInfo.values.size() << L"\r\n";
    RecordCommentLines(ss.str(), infoBegin, ss.str().size(), spans);
    // RecordCommentLines classifies the whole info block as comments. Re-append
    // the underlying type span so the specific model-derived range wins.
    if (!underlyingDisplay.empty()) {
        spans.push_back({ underlyingInfoBegin,
                          underlyingInfoBegin + underlyingDisplay.size(),
                          SyntaxKind::Type });
    }
    return ss.str();
}

std::wstring PDBHeaderGenerator::GenerateFunctionHeaderViewDocument(
    const FunctionInfo& func, NumberDisplayMode numberMode,
    std::vector<EmittedSpan>& spans) {
    (void)numberMode;
    auto& lang = LanguageManager::GetInstance();
    std::wostringstream ss;
    ss << lang.GetString(L"comment_function_decl", L"// Function Declaration")
       << L"\r\n\r\n";
    const size_t signatureBegin = ss.str().size();
    if (!func.returnType.empty()) {
        AppendDeclarationAnnotated(ss, func.returnTypeRef, L"", &spans);
        ss << L" ";
    }
    if (func.isMemberFunction && !func.className.empty()) {
        const size_t classBegin = ss.str().size();
        ss << func.className;
        spans.push_back({ classBegin, classBegin + func.className.size(),
                          SyntaxKind::Type });
        ss << L"::";
    }
    std::wstring functionName = func.undecoratedName.empty() ? func.name
                                                             : func.undecoratedName;
    const size_t paren = functionName.find(L'(');
    if (paren != std::wstring::npos) functionName = functionName.substr(0, paren);
    const size_t nameBegin = ss.str().size();
    ss << functionName;
    if (!functionName.empty()) {
        spans.push_back({ nameBegin, nameBegin + functionName.size(),
                          SyntaxKind::Function });
    }
    ss << L"(";
    for (size_t i = 0; i < func.parameters.size(); ++i) {
        if (i > 0) ss << L", ";
        const auto& parameter = func.parameters[i];
        if (parameter.typeRef.kind == TypeRefKind::Named &&
            parameter.typeRef.name.empty()) {
            const size_t paramBegin = ss.str().size();
            ss << parameter.name;
            if (!parameter.name.empty()) {
                spans.push_back({ paramBegin, paramBegin + parameter.name.size(),
                                  SyntaxKind::Identifier });
            }
        } else {
            AppendDeclarationAnnotated(ss, parameter.typeRef, parameter.name, &spans);
        }
    }
    ss << L");\r\n\r\n";

    const size_t infoBegin = ss.str().size();
    ss << lang.GetString(L"comment_additional_info", L"// Additional Information:")
       << L"\r\n";
    if (func.rva != 0) {
        ss << lang.GetString(L"comment_rva", L"// RVA: ") << L"0x" << std::hex
           << func.rva << std::dec << L"\r\n";
    }
    if (func.virtualAddress != 0) {
        ss << lang.GetString(L"comment_virtual_address", L"// Virtual Address: ")
           << L"0x" << std::hex << func.virtualAddress << std::dec << L"\r\n";
    }
    if (func.size != 0) {
        ss << lang.GetString(L"comment_size", L"// Size: ") << func.size
           << lang.GetString(L"comment_bytes", L" bytes") << L"\r\n";
    }
    if (func.isStatic) {
        ss << lang.GetString(L"comment_static_yes", L"// Static: Yes") << L"\r\n";
    }
    if (func.isVirtual) {
        ss << lang.GetString(L"comment_virtual_yes", L"// Virtual: Yes") << L"\r\n";
    }
    if (func.isMemberFunction && !func.className.empty()) {
        ss << lang.GetString(L"comment_class", L"// Class: ") << func.className
           << L"\r\n";
    }
    RecordCommentLines(ss.str(), infoBegin, ss.str().size(), spans);
    if (!func.className.empty()) {
        RecordWholeWordOccurrences(ss.str(), func.className, SyntaxKind::Type,
                                   infoBegin, spans);
    }
    return ss.str();
}
std::wstring PDBHeaderGenerator::GenerateGlobalVariableHeaderViewDocument(
    const GlobalVariableInfo& var, NumberDisplayMode numberMode,
    std::vector<EmittedSpan>& spans) {
    (void)numberMode;
    auto& lang = LanguageManager::GetInstance();
    std::wostringstream ss;
    ss << lang.GetString(L"comment_global_variable_decl",
                         L"// Global Variable Declaration")
       << L"\r\n\r\n";
    AppendDeclarationAnnotated(ss, var.typeRef, var.name, &spans);
    ss << L";\r\n\r\n";

    const size_t infoBegin = ss.str().size();
    ss << lang.GetString(L"comment_additional_info", L"// Additional Information:")
       << L"\r\n";
    if (var.rva != 0) {
        ss << lang.GetString(L"comment_rva", L"// RVA: ") << L"0x" << std::hex
           << var.rva << std::dec << L"\r\n";
    }
    if (var.virtualAddress != 0) {
        ss << lang.GetString(L"comment_virtual_address", L"// Virtual Address: ")
           << L"0x" << std::hex << var.virtualAddress << std::dec << L"\r\n";
    }
    if (var.size != 0) {
        ss << lang.GetString(L"comment_size", L"// Size: ") << var.size
           << lang.GetString(L"comment_bytes", L" bytes") << L"\r\n";
    }
    RecordCommentLines(ss.str(), infoBegin, ss.str().size(), spans);
    return ss.str();
}
