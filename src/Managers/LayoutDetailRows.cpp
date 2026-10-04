#include "LayoutDetailRows.h"
#include "LanguageManager.h"
#include "PDBHeaderGenerator.h"
#include "PDBParser.h"
#include <sstream>

std::wstring DescribeLayoutIssues(const TypeLayoutModel& layout) {
    std::wstring description;
    auto& lang = LanguageManager::GetInstance();
    for (const auto& issue : layout.issues) {
        if (!description.empty()) description += L"; ";
        description += lang.GetString(std::wstring(L"comment_issue_") + issue.code,
                                      issue.code);
        if (!issue.detail.empty()) description += L": " + issue.detail;
    }
    if (description.empty()) {
        description = lang.GetString(L"prop_no_issues", L"(none)");
    }
    return description;
}

std::wstring DescribeMemberDeclarationRow(const TypeLayoutMember& member,
                                          NumberDisplayMode numberMode,
                                          std::wstring* offsetText) {
    auto& lang = LanguageManager::GetInstance();
    std::wstringstream declaration;
    if (member.isUnionMember) {
        declaration << lang.GetString(L"prop_flattened_union_member",
                                      L"[anonymous union] ")
                    << lang.GetString(L"prop_union_group_prefix", L"group ")
                    << member.unionGroup << L" ";
    }
    const std::wstring access = PDBParser::AccessTypeToString(member.access);
    if (!access.empty()) declaration << access << L" ";
    if (member.isStatic) declaration << L"static ";
    if (member.isBitfield && member.bitSize > 0) {
        declaration << PDBHeaderGenerator::RenderDeclaration(
                           member.typeRef, member.name, true)
                    << L" : " << member.bitSize;
    } else if (member.anonymousLayout) {
        const ClassInfo& aggregate = *member.anonymousLayout;
        declaration << (aggregate.isUnion ? L"union" : L"struct")
                    << (member.name.empty() ? L"" : L" " + member.name);
    } else {
        declaration << PDBHeaderGenerator::RenderDeclaration(
            member.typeRef, member.name, true);
    }

    if (offsetText) {
        std::wstringstream offset;
        offset << lang.GetString(L"col_offset", L"Offset: ")
               << PDBHeaderGenerator::FormatOffset(
                      member.offsetKnown ? member.offset : -1,
                      numberMode, member.offsetReconstructed);
        if (member.isBitfield && member.bitSize > 0) {
            offset << L", " << lang.GetString(L"col_bit_position",
                                              L"Bit Position: ")
                   << member.bitPosition
                   << L", " << lang.GetString(L"col_bit_size", L"Bit Size: ")
                   << member.bitSize;
        }
        *offsetText = offset.str();
    }
    return declaration.str();
}

std::vector<LayoutDetailRow> BuildClassDetailRows(
    const ClassInfo& type, const TypeLayoutModel& layout,
    NumberDisplayMode numberMode, bool expandBaseClasses, bool inventoryOnly) {
    auto& lang = LanguageManager::GetInstance();
    std::vector<LayoutDetailRow> rows;
    auto addItem = [&rows](const std::wstring& name, const std::wstring& value) {
        rows.push_back({ name, value });
    };

    addItem(lang.GetString(L"prop_name", L"Name"), type.name);
    std::wstring typeName = lang.GetString(L"type_class", L"Class");
    if (type.isStruct) typeName = lang.GetString(L"type_struct", L"Struct");
    else if (type.isUnion) typeName = lang.GetString(L"type_union", L"Union");
    addItem(lang.GetString(L"prop_type", L"Type"), typeName);
    addItem(lang.GetString(L"prop_reconstruction", L"Reconstruction"),
            TypeLayoutModel::GradeName(layout.grade));
    addItem(lang.GetString(L"prop_reconstruction_issues", L"Issues"),
            DescribeLayoutIssues(layout));
    if (inventoryOnly) {
        addItem(lang.GetString(L"prop_materializing", L"Detailed type"),
                lang.GetString(L"prop_materializing_pending",
                               L"Loading members..."));
    }
    addItem(lang.GetString(L"col_size", L"Size"),
            PDBHeaderGenerator::FormatNumber(type.size, numberMode));

    if (!type.baseClasses.empty()) {
        std::wstring baseStr;
        for (size_t i = 0; i < type.baseClasses.size(); ++i) {
            if (i > 0) baseStr += L", ";
            baseStr += type.baseClasses[i].name;
        }
        addItem(lang.GetString(L"prop_base_classes", L"Base Classes"), baseStr);
    }

    addItem(lang.GetString(L"prop_member_count", L"Member Count"),
            std::to_wstring(layout.members.size()));
    addItem(lang.GetString(L"col_virtual_function_count",
                           L"Virtual Function Count"),
            std::to_wstring(type.virtualFunctions.size()));
    addItem(L"", L"");

    if (!type.virtualFunctions.empty()) {
        addItem(lang.GetString(L"prop_virtual_function_table",
                               L"--- Virtual Function Table ---"), L"");
        for (const auto& vfunc : type.virtualFunctions) {
            std::wstringstream ssVFunc;
            ssVFunc << lang.GetString(L"comment_vtable_slot_prefix",
                                      L"// [slot ")
                    << vfunc.vtableIndex << L"] " << vfunc.returnType << L" "
                    << vfunc.name;
            std::wstringstream ssAddr;
            if (vfunc.rva != 0) {
                ssAddr << L"RVA: 0x" << std::hex << vfunc.rva;
            }
            if (vfunc.virtualAddress != 0) {
                if (vfunc.rva != 0) ssAddr << L", ";
                ssAddr << L"VA: 0x" << std::hex << vfunc.virtualAddress;
            }
            addItem(ssVFunc.str(), ssAddr.str());
        }
        addItem(L"", L"");
    }

    if (expandBaseClasses && !type.baseClasses.empty()) {
        std::wstring activeBaseClass;
        for (const auto& member : layout.members) {
            if (member.fromBaseClass && member.baseClassName != activeBaseClass) {
                if (!activeBaseClass.empty()) addItem(L"", L"");
                activeBaseClass = member.baseClassName;
                addItem(lang.GetString(L"prop_expanded_from_base",
                                       L"--- Expanded from base class: ") +
                            activeBaseClass + L" ---", L"");
            }
            std::wstring offsetText;
            addItem(DescribeMemberDeclarationRow(member, numberMode, &offsetText),
                    offsetText);
        }
        if (!activeBaseClass.empty()) addItem(L"", L"");
    } else {
        addItem(lang.GetString(L"prop_members_list", L"--- Member List ---"), L"");
        for (const auto& member : layout.members) {
            std::wstring offsetText;
            addItem(DescribeMemberDeclarationRow(member, numberMode, &offsetText),
                    offsetText);
        }
    }
    return rows;
}

std::vector<LayoutDetailRow> BuildEnumDetailRows(
    const EnumInfo& type, const EnumLayoutModel& layout,
    NumberDisplayMode numberMode) {
    auto& lang = LanguageManager::GetInstance();
    std::vector<LayoutDetailRow> rows;
    auto addItem = [&rows](const std::wstring& name, const std::wstring& value) {
        rows.push_back({ name, value });
    };

    addItem(lang.GetString(L"prop_name", L"Name"), type.name);
    addItem(lang.GetString(L"col_type", L"Underlying Type"),
            type.underlyingType.empty()
                ? lang.GetString(L"comment_na", L"N/A")
                : type.underlyingType);
    addItem(lang.GetString(L"prop_reconstruction", L"Reconstruction"),
            TypeLayoutModel::GradeName(layout.grade));
    std::wstring issueDescription;
    for (const auto& issue : layout.issues) {
        if (!issueDescription.empty()) issueDescription += L"; ";
        issueDescription += lang.GetString(
            std::wstring(L"comment_issue_") + issue.code, issue.code);
        if (!issue.detail.empty()) issueDescription += L": " + issue.detail;
    }
    if (issueDescription.empty()) {
        issueDescription = lang.GetString(L"prop_no_issues", L"(none)");
    }
    addItem(lang.GetString(L"prop_reconstruction_issues", L"Issues"),
            issueDescription);
    addItem(lang.GetString(L"col_member_count", L"Value Count"),
            std::to_wstring(type.values.size()));
    addItem(L"", L"");

    addItem(lang.GetString(L"prop_members_list", L"--- Member List ---"), L"");
    for (const auto& value : type.values) {
        addItem(value.name,
                PDBHeaderGenerator::FormatNumber(
                    static_cast<ULONGLONG>(value.value), numberMode));
    }
    return rows;
}
