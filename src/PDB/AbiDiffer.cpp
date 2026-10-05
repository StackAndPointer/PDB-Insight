#include "AbiDiffer.h"
#include "PDBExporter.h"
#include "TypeLayoutModel.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace {
const wchar_t* ChangeKindName(AbiChangeKind kind) {
    switch (kind) {
    case AbiChangeKind::TypeAdded: return L"type-added";
    case AbiChangeKind::TypeRemoved: return L"type-removed";
    case AbiChangeKind::TypeSizeChanged: return L"type-size-changed";
    case AbiChangeKind::BaseChanged: return L"base-changed";
    case AbiChangeKind::MemberOverlapChanged: return L"member-overlap-changed";
    case AbiChangeKind::MemberAdded: return L"member-added";
    case AbiChangeKind::MemberRemoved: return L"member-removed";
    case AbiChangeKind::MemberOffsetChanged: return L"member-offset-changed";
    case AbiChangeKind::MemberSizeChanged: return L"member-size-changed";
    case AbiChangeKind::MemberTypeChanged: return L"member-type-changed";
    case AbiChangeKind::VirtualFunctionAdded: return L"virtual-function-added";
    case AbiChangeKind::VirtualFunctionRemoved: return L"virtual-function-removed";
    case AbiChangeKind::VirtualFunctionIndexChanged: return L"virtual-function-index-changed";
    case AbiChangeKind::ReconstructionChanged: return L"reconstruction-changed";
    }
    return L"unknown";
}

std::wstring NumberLabel(ULONGLONG value) {
    std::wostringstream ss;
    ss << L"0x" << std::hex << value;
    return ss.str();
}

std::wstring OffsetLabel(LONG value) {
    if (value < 0) return L"";
    return NumberLabel(static_cast<ULONGLONG>(value));
}

void Add(std::vector<AbiChange>& changes, AbiChangeKind kind,
         const std::wstring& typeName, const std::wstring& detail,
         const std::wstring& before, const std::wstring& after,
         bool breaking) {
    changes.push_back({kind, typeName, detail, before, after, breaking});
}

using TypeMap = std::map<std::wstring, const ClassInfo*>;

TypeMap BuildTypeMap(const ModuleInfo& module) {
    TypeMap map;
    auto add = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) map[type.name] = &type;
    };
    add(module.classes);
    add(module.structs);
    add(module.unions);
    return map;
}

// ABI membership is taken from the shared TypeLayoutModel rather than the raw
// ClassInfo member list. The model is what every other surface renders, and it
// is the only place that carries DIA-flattened anonymous-union members (which
// share an offset) and base-expanded members. Diffing raw ClassInfo members
// would silently ignore exactly those features.
using LayoutMemberMap = std::map<std::wstring, const TypeLayoutMember*>;

void CollectLayoutMembers(const TypeLayoutModel& layout, LayoutMemberMap& out) {
    for (const auto& member : layout.members) {
        if (member.name.empty()) continue;
        // Base-expanded members are keyed by owner so two bases with the same
        // member name cannot collide into one entry.
        const std::wstring key = member.fromBaseClass && !member.baseClassName.empty()
            ? member.baseClassName + L"::" + member.name
            : member.name;
        out[key] = &member;
    }
}

void CompareType(const ModuleInfo& beforeModule, const ClassInfo& before,
                 const ModuleInfo& afterModule, const ClassInfo& after,
                 std::vector<AbiChange>& changes) {
    if (before.size != after.size) {
        Add(changes, AbiChangeKind::TypeSizeChanged, after.name, L"size",
            NumberLabel(before.size), NumberLabel(after.size), true);
    }
    if (before.baseClasses.size() != after.baseClasses.size()) {
        Add(changes, AbiChangeKind::BaseChanged, after.name, L"base-count",
            std::to_wstring(before.baseClasses.size()),
            std::to_wstring(after.baseClasses.size()), true);
    } else {
        for (size_t i = 0; i < before.baseClasses.size(); ++i) {
            if (before.baseClasses[i].name != after.baseClasses[i].name ||
                before.baseClasses[i].offset != after.baseClasses[i].offset) {
                Add(changes, AbiChangeKind::BaseChanged, after.name,
                    L"base[" + std::to_wstring(i) + L"]",
                    before.baseClasses[i].name + L"@" + OffsetLabel(before.baseClasses[i].offset),
                    after.baseClasses[i].name + L"@" + OffsetLabel(after.baseClasses[i].offset),
                    true);
            }
        }
    }

    const TypeLayoutModel beforeLayout = TypeLayoutModel::Build(
        before, &beforeModule, true, false);
    const TypeLayoutModel afterLayout = TypeLayoutModel::Build(
        after, &afterModule, true, false);
    // ABI tooling must distinguish structural changes from changes in how much
    // trust the reconstruction deserves. A PDB can keep the same bytes but
    // lose a base body or a nested type spelling, which moves a type from
    // exact to layout-only without moving a single offset.
    if (beforeLayout.grade != afterLayout.grade) {
        Add(changes, AbiChangeKind::ReconstructionChanged, after.name,
            L"grade", TypeLayoutModel::GradeName(beforeLayout.grade),
            TypeLayoutModel::GradeName(afterLayout.grade), true);
    }
    LayoutMemberMap beforeMembers;
    LayoutMemberMap afterMembers;
    CollectLayoutMembers(beforeLayout, beforeMembers);
    CollectLayoutMembers(afterLayout, afterMembers);

    for (const auto& entry : beforeMembers) {
        auto it = afterMembers.find(entry.first);
        if (it == afterMembers.end()) {
            Add(changes, AbiChangeKind::MemberRemoved, after.name, entry.first,
                entry.second->type, L"", true);
            continue;
        }
        const TypeLayoutMember& beforeMember = *entry.second;
        const TypeLayoutMember& afterMember = *it->second;
        if (beforeMember.offsetKnown && afterMember.offsetKnown &&
            beforeMember.offset != afterMember.offset) {
            Add(changes, AbiChangeKind::MemberOffsetChanged, after.name, entry.first,
                OffsetLabel(beforeMember.offset), OffsetLabel(afterMember.offset), true);
        }
        if (beforeMember.sizeKnown && afterMember.sizeKnown &&
            beforeMember.size != afterMember.size) {
            Add(changes, AbiChangeKind::MemberSizeChanged, after.name, entry.first,
                NumberLabel(beforeMember.size), NumberLabel(afterMember.size), true);
        }
        if (beforeMember.type != afterMember.type) {
            Add(changes, AbiChangeKind::MemberTypeChanged, after.name, entry.first,
                beforeMember.type, afterMember.type, true);
        }
    }
    for (const auto& entry : afterMembers) {
        if (beforeMembers.find(entry.first) == beforeMembers.end()) {
            Add(changes, AbiChangeKind::MemberAdded, after.name, entry.first,
                L"", entry.second->type, true);
        }
    }

    // Overlap structure is part of the ABI: a flattened anonymous union that
    // gains or loses aliases changes how callers may interpret the bytes, even
    // when no member offset moves. Report it explicitly instead of letting it
    // hide inside the union group ids.
    std::map<unsigned int, size_t> beforeGroups;
    std::map<unsigned int, size_t> afterGroups;
    for (const auto& member : beforeLayout.members) {
        if (member.isUnionMember && member.unionGroup != 0) ++beforeGroups[member.unionGroup];
    }
    for (const auto& member : afterLayout.members) {
        if (member.isUnionMember && member.unionGroup != 0) ++afterGroups[member.unionGroup];
    }
    for (const auto& entry : beforeGroups) {
        auto it = afterGroups.find(entry.first);
        if (it == afterGroups.end() || it->second != entry.second) {
            Add(changes, AbiChangeKind::MemberOverlapChanged, after.name,
                L"union-group[" + std::to_wstring(entry.first) + L"]",
                std::to_wstring(entry.second),
                it == afterGroups.end() ? L"0" : std::to_wstring(it->second), true);
        }
    }
    for (const auto& entry : afterGroups) {
        if (beforeGroups.find(entry.first) == beforeGroups.end()) {
            Add(changes, AbiChangeKind::MemberOverlapChanged, after.name,
                L"union-group[" + std::to_wstring(entry.first) + L"]",
                L"0", std::to_wstring(entry.second), true);
        }
    }

    std::map<std::wstring, const VirtualFunctionInfo*> beforeVirtual;
    std::map<std::wstring, const VirtualFunctionInfo*> afterVirtual;
    for (const auto& function : before.virtualFunctions) {
        if (!function.name.empty()) beforeVirtual[function.name] = &function;
    }
    for (const auto& function : after.virtualFunctions) {
        if (!function.name.empty()) afterVirtual[function.name] = &function;
    }
    for (const auto& entry : beforeVirtual) {
        auto it = afterVirtual.find(entry.first);
        if (it == afterVirtual.end()) {
            Add(changes, AbiChangeKind::VirtualFunctionRemoved, after.name, entry.first,
                std::to_wstring(entry.second->vtableIndex), L"", true);
        } else if (entry.second->vtableIndex != it->second->vtableIndex) {
            Add(changes, AbiChangeKind::VirtualFunctionIndexChanged, after.name, entry.first,
                std::to_wstring(entry.second->vtableIndex),
                std::to_wstring(it->second->vtableIndex), true);
        }
    }
    for (const auto& entry : afterVirtual) {
        if (beforeVirtual.find(entry.first) == beforeVirtual.end()) {
            Add(changes, AbiChangeKind::VirtualFunctionAdded, after.name, entry.first,
                L"", std::to_wstring(entry.second->vtableIndex), true);
        }
    }
}
}

AbiDiffResult AbiDiffer::Compare(const ModuleInfo& before, const ModuleInfo& after) {
    AbiDiffResult result;
    const TypeMap beforeTypes = BuildTypeMap(before);
    const TypeMap afterTypes = BuildTypeMap(after);
    for (const auto& entry : beforeTypes) {
        auto it = afterTypes.find(entry.first);
        if (it == afterTypes.end()) {
            Add(result.changes, AbiChangeKind::TypeRemoved, entry.first, L"",
                NumberLabel(entry.second->size), L"", true);
        } else {
            CompareType(before, *entry.second, after, *it->second, result.changes);
        }
    }
    for (const auto& entry : afterTypes) {
        if (beforeTypes.find(entry.first) == beforeTypes.end()) {
            Add(result.changes, AbiChangeKind::TypeAdded, entry.first, L"",
                L"", NumberLabel(entry.second->size), false);
        }
    }
    for (const auto& change : result.changes) {
        if (change.breaking) ++result.breakingChanges;
    }
    return result;
}

bool AbiDiffer::WriteJson(const AbiDiffResult& result, const std::wstring& filePath) {
    std::wostringstream json;
    json << L"{\n";
    json << L"  \"schema\": \"pdb-insight.abi-diff/1\",\n";
    json << L"  \"breakingChanges\": " << result.breakingChanges << L",\n";
    json << L"  \"changes\": [\n";
    for (size_t i = 0; i < result.changes.size(); ++i) {
        const auto& change = result.changes[i];
        json << L"    { \"kind\": \"" << ChangeKindName(change.kind)
             << L"\", \"type\": \"" << PDBExporter::EscapeJson(change.typeName)
             << L"\", \"detail\": \"" << PDBExporter::EscapeJson(change.detail)
             << L"\", \"before\": \"" << PDBExporter::EscapeJson(change.before)
             << L"\", \"after\": \"" << PDBExporter::EscapeJson(change.after)
             << L"\", \"breaking\": " << (change.breaking ? L"true" : L"false") << L" }";
        if (i + 1 < result.changes.size()) json << L",";
        json << L"\n";
    }
    json << L"  ]\n}\n";
    return PDBExporter::WriteUtf8File(filePath, json.str());
}
