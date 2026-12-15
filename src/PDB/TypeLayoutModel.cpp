#include "TypeLayoutModel.h"
#include "PDBHeaderGenerator.h"
#include <algorithm>
#include <functional>
#include <set>
#include <unordered_set>

namespace {

const ClassInfo* FindClass(const std::wstring& name, const ModuleInfo* module) {
    if (!module || name.empty()) return nullptr;
    auto match = [&](const std::vector<ClassInfo>& types) -> const ClassInfo* {
        for (const auto& type : types) {
            if (type.name == name) return &type;
            if (PDBHeaderGenerator::FlattenName(type.name) ==
                PDBHeaderGenerator::FlattenName(name)) {
                return &type;
            }
        }
        return nullptr;
    };
    if (const ClassInfo* found = match(module->classes)) return found;
    if (const ClassInfo* found = match(module->structs)) return found;
    return match(module->unions);
}

bool ContainsTemplateSyntax(const std::wstring& name) {
    return name.find(L'<') != std::wstring::npos ||
           name.find(L'>') != std::wstring::npos;
}

std::vector<std::wstring> SplitTemplateArguments(const std::wstring& source) {
    std::vector<std::wstring> arguments;
    std::wstring current;
    int depth = 0;
    for (wchar_t ch : source) {
        if (ch == L'<' || ch == L'(' || ch == L'[') {
            ++depth;
        } else if (ch == L'>' || ch == L')' || ch == L']') {
            if (depth > 0) --depth;
        }
        if (ch == L',' && depth == 0) {
            const size_t begin = current.find_first_not_of(L" \t\r\n");
            const size_t end = current.find_last_not_of(L" \t\r\n");
            arguments.push_back(begin == std::wstring::npos
                ? L"" : current.substr(begin, end - begin + 1));
            current.clear();
            continue;
        }
        current.push_back(ch);
    }
    const size_t begin = current.find_first_not_of(L" \t\r\n");
    const size_t end = current.find_last_not_of(L" \t\r\n");
    if (begin != std::wstring::npos) {
        arguments.push_back(current.substr(begin, end - begin + 1));
    }
    return arguments;
}

TemplateInstanceInfo ParseTemplateInstance(const std::wstring& name) {
    TemplateInstanceInfo info;
    const size_t open = name.find(L'<');
    if (open == std::wstring::npos) return info;

    int depth = 0;
    size_t close = std::wstring::npos;
    for (size_t i = open; i < name.size(); ++i) {
        if (name[i] == L'<') {
            ++depth;
        } else if (name[i] == L'>') {
            if (depth > 0) --depth;
            if (depth == 0) close = i;
        }
    }
    if (close == std::wstring::npos) {
        const size_t fallbackClose = name.rfind(L'>');
        if (fallbackClose == std::wstring::npos || fallbackClose < open) {
            return info;
        }
        close = fallbackClose;
    }
    info.isInstance = true;
    info.baseName = name.substr(0, open);
    info.arguments = SplitTemplateArguments(name.substr(open + 1, close - open - 1));
    return info;
}


bool IsAnonymousName(const std::wstring& name) {
    return name.empty() || name == L"anonymous" ||
           name.find(L"<anonymous") != std::wstring::npos ||
           name.find(L"<unnamed") != std::wstring::npos;
}

bool IsBuiltInType(const std::wstring& name) {
    static const std::unordered_set<std::wstring> builtins = {
        L"void", L"bool", L"char", L"signed char", L"unsigned char",
        L"short", L"unsigned short", L"int", L"unsigned int",
        L"long", L"unsigned long", L"long long", L"unsigned long long",
        L"float", L"double", L"long double", L"wchar_t", L"char8_t",
        L"char16_t", L"char32_t", L"__int8", L"__int16", L"__int32",
        L"__int64", L"__uint8", L"__uint16", L"__uint32", L"__uint64"
    };
    return builtins.find(name) != builtins.end();
}

void AddIssue(std::vector<TypeLayoutIssue>& issues,
              const wchar_t* code, const std::wstring& detail,
              bool blocksCompile = false,
              bool requiresExternalDeclaration = false) {
    for (const auto& issue : issues) {
        if (issue.code == code && issue.detail == detail) return;
    }
    issues.push_back({code, detail, blocksCompile,
                       requiresExternalDeclaration});
}

void InspectTypeRef(const TypeRef& type, const ModuleInfo* module,
                    std::vector<TypeLayoutIssue>& issues) {
    if (type.isUnresolved) {
        // A wrapper can carry the unresolved flag even when its child still
        // holds usable identity. Pointers, references, arrays, and functions
        // are declarator wrappers: the target type decides whether the member
        // is a resolvable external dependency or an unrepairable unknown.
        // Falling through here would turn a readable array/function spelling
        // into a blanket unresolved_type issue.
        if ((type.kind == TypeRefKind::Pointer ||
             type.kind == TypeRefKind::Reference ||
             type.kind == TypeRefKind::Array ||
             type.kind == TypeRefKind::Function) &&
            type.child) {
            InspectTypeRef(*type.child, module, issues);
            if (type.kind == TypeRefKind::Function) {
                for (const auto& parameter : type.functionParameters) {
                    InspectTypeRef(parameter, module, issues);
                }
            }
            return;
        }
        // The renderer will emit a /* template-param */ placeholder for this
        // position. Any declaration containing it cannot be treated as exact.
        AddIssue(issues, L"unresolved_type", type.name, true);
        return;
    }
    switch (type.kind) {
    case TypeRefKind::Named:
        if (ContainsTemplateSyntax(type.name)) {
            AddIssue(issues, L"template_instance", type.name);
        } else if (IsAnonymousName(type.name)) {
            AddIssue(issues, L"anonymous_type", type.name, true);
        } else if (!type.name.empty() && !IsBuiltInType(type.name) &&
                   !FindClass(type.name, module) &&
                   type.name.find(L"<") == std::wstring::npos) {
            // Do not guess whether an unknown name is a typedef, an SDK alias,
            // or an external UDT. Every unresolved named type lowers trust in
            // the declaration, so surface it explicitly instead of emitting a
            // header that merely looks complete.
            AddIssue(issues, L"external_type", type.name, true, true);
        }
        break;
    case TypeRefKind::Pointer:
    case TypeRefKind::Reference:
    case TypeRefKind::Array:
        if (type.child) {
            InspectTypeRef(*type.child, module, issues);
        }
        // A forward-declared pointer target is still a real compile-time
        // dependency. DIA can render the spelling even when the target UDT is
        // not materialized in this module, so treat a named target that the
        // module does not define as requiring a declaration.
        if (type.child && type.child->kind == TypeRefKind::Named &&
            !type.child->name.empty() && !type.child->isUnresolved &&
            !IsBuiltInType(type.child->name) &&
            !ContainsTemplateSyntax(type.child->name) &&
            !FindClass(type.child->name, module)) {
            AddIssue(issues, L"external_type", type.child->name, true, true);
        }
        break;
    case TypeRefKind::Function:
        if (type.child) InspectTypeRef(*type.child, module, issues);
        for (const auto& parameter : type.functionParameters) {
            InspectTypeRef(parameter, module, issues);
        }
        break;
    }
}

void ClassifyGrade(std::vector<TypeLayoutIssue>& issues,
                   ReconstructionGrade* grade) {
    if (!grade) return;
    // Four grades, in descending order of trust:
    //   exact      - nothing below applies
    //   partial    - template/anonymous spelling gaps, declaration still compiles
    //   layout-only- size/offsets trustworthy, but a dependency must be supplied
    //   unresolved - type identity itself is unknown, so even the layout is a guess
    //
    // The key distinction is *why* a declaration is blocked. An external
    // dependency (`requiresExternalDeclaration`) is a resolvable gap: supplying
    // the include/forward-declaration makes the declaration compile, so the
    // layout stays trustworthy and the grade is `layout-only`. An unresolved
    // type identity cannot be repaired by the caller, so it is `unresolved`.
    // Track the strongest signal explicitly so a later partial/layout issue
    // cannot overwrite an already-established stronger one.
    bool unresolved = false;
    bool layoutOnly = false;
    bool partial = false;
    for (const auto& issue : issues) {
        if (issue.code == L"unresolved_type" || issue.code == L"anonymous_type" ||
            issue.code == L"cyclic_base" || issue.code == L"depth_limit") {
            unresolved = true;
        } else if (issue.code == L"external_type" ||
                   issue.code == L"external_base" ||
                   issue.code == L"virtual_base") {
            // External/virtual dependencies block a standalone compile but do
            // not invalidate the recovered offsets.
            layoutOnly = true;
        } else if (issue.blocksCompile) {
            // Unknown blocking issue: be conservative.
            unresolved = true;
        }

        if (issue.code == L"template_instance") {
            partial = true;
        } else if (issue.code == L"offset_unknown" ||
                   issue.code == L"offset_reconstructed" ||
                   issue.code == L"bitfield" ||
                   issue.code == L"vtable_slot") {
            layoutOnly = true;
        }
    }
    if (unresolved) {
        *grade = ReconstructionGrade::Unresolved;
    } else if (layoutOnly) {
        *grade = ReconstructionGrade::LayoutOnly;
    } else if (partial) {
        *grade = ReconstructionGrade::Partial;
    }
}

}  // namespace

const wchar_t* TypeLayoutModel::GradeName(ReconstructionGrade grade) {
    switch (grade) {
    case ReconstructionGrade::Exact: return L"exact";
    case ReconstructionGrade::Partial: return L"partial";
    case ReconstructionGrade::LayoutOnly: return L"layout-only";
    case ReconstructionGrade::Unresolved: return L"unresolved";
    }
    return L"unresolved";
}

EnumLayoutModel TypeLayoutModel::BuildEnum(const EnumInfo& type) {
    EnumLayoutModel model;
    model.typeName = type.name;
    model.size = 0;
    model.grade = ReconstructionGrade::Exact;
    if (type.name.empty()) {
        AddIssue(model.issues, L"anonymous_type", type.name, true);
    }
    if (type.underlyingType.empty()) {
        AddIssue(model.issues, L"enum_underlying_unknown", type.name);
    }
    if (type.values.empty()) {
        AddIssue(model.issues, L"enum_values_unknown", type.name);
    }
    for (const auto& value : type.values) {
        if (value.name.empty()) {
            AddIssue(model.issues, L"enum_value_name_unknown", type.name);
            break;
        }
    }
    for (const auto& issue : model.issues) {
        if (issue.code == L"anonymous_type") {
            model.grade = ReconstructionGrade::Unresolved;
            break;
        }
        if (issue.code == L"enum_underlying_unknown" ||
            issue.code == L"enum_values_unknown" ||
            issue.code == L"enum_value_name_unknown") {
            model.grade = ReconstructionGrade::Partial;
        }
    }
    return model;
}
TypeLayoutModel TypeLayoutModel::Build(const ClassInfo& row,
                                       const ModuleInfo* module,
                                       bool expandBaseClasses,
                                       bool flattenForC) {
    RecordView detail(row);
    const auto& type = detail.get();
    TypeLayoutModel model;
    model.typeName = type.name;
    model.kind = type.isUnion ? L"union" : (type.isStruct ? L"struct" : L"class");
    model.size = type.size;
    model.alignment = type.alignment;
    model.alignmentKnown = type.alignmentKnown;
    model.templateInfo = ParseTemplateInstance(type.name);
    model.bases = type.baseClasses;
    model.nestedTypes = type.nestedTypes;
    model.virtualFunctions = type.virtualFunctions;
    model.expandBaseClasses = expandBaseClasses;
    model.flattenForC = flattenForC;
    model.grade = ReconstructionGrade::Exact;

    // Canonical section list for text renderers and GUI tables. Kept in one
    // place so header output, JSON consumers, and display surfaces cannot drift
    // apart on which sections exist for a fully reconstructed record.
    auto appendSection = [&model](const wchar_t* section) {
        model.displaySections.push_back(section);
    };
    if (!type.baseClasses.empty()) appendSection(L"base-classes");
    if (!type.nestedTypes.empty()) appendSection(L"nested-types");
    if (!type.virtualFunctions.empty()) appendSection(L"virtual-functions");
    appendSection(L"members");

    if (model.templateInfo.isInstance) {
        AddIssue(model.issues, L"template_instance", type.name);
    }
    if (IsAnonymousName(type.name)) {
        AddIssue(model.issues, L"anonymous_type", type.name, true);
    }
    if (!type.alignmentKnown) {
        // DIA does not expose record alignment. When we could not derive it
        // from members the value is an inference, not a known fact.
        AddIssue(model.issues, L"alignment_inferred", type.name);
    }
    for (const auto& vfunc : type.virtualFunctions) {
        if (vfunc.vtableIndex >= 0) {
            AddIssue(model.issues, L"vtable_slot", vfunc.name);
        }
    }

    std::set<std::pair<const ClassInfo*, LONG>> active;
    std::function<void(const ClassInfo&, LONG, bool,
                       const std::wstring&, bool, int)> collect;
    collect = [&](const ClassInfo& source, LONG currentOffset, bool offsetKnown,
                  const std::wstring& baseName, bool fromBase, int depth) {
        RecordView detail(source);
        const auto& current = detail.get();
        if (depth > 32) {
            AddIssue(model.issues, L"depth_limit", current.name);
            return;
        }
        if (!active.insert({&source, currentOffset}).second) {
            AddIssue(model.issues, L"cyclic_base", current.name);
            return;
        }

        if (!flattenForC && !fromBase) {
            for (const auto& base : current.baseClasses) {
                if (!FindClass(base.name, module)) {
                    AddIssue(model.issues, L"external_base", base.name, true,
                             true);
                }
            }
        }

        if (flattenForC && expandBaseClasses) {
            for (const auto& base : current.baseClasses) {
                if (base.inheritanceType == PDB_INHERITANCE_VIRTUAL) {
                    AddIssue(model.issues, L"virtual_base", base.name);
                    continue;
                }
                const ClassInfo* baseType = FindClass(base.name, module);
                if (!baseType) {
                    AddIssue(model.issues, L"external_base", base.name, true,
                             true);
                    continue;
                }
                const LONG baseOrigin = offsetKnown
                    ? PDBHeaderGenerator::ResolveOffset(base.offset, currentOffset)
                    : -1;
                collect(*baseType, baseOrigin, baseOrigin >= 0,
                        base.name.empty() ? baseName : base.name, true, depth + 1);
            }
        } else if (expandBaseClasses) {
            for (const auto& base : current.baseClasses) {
                // DIA reports offset 0 for virtual bases that actually live
                // later in the object behind a vbptr. Expanding those members
                // at offset 0 would fabricate a second copy of the base at the
                // object start, so keep them out of the expanded member list
                // and record why.
                if (base.inheritanceType == PDB_INHERITANCE_VIRTUAL) {
                    AddIssue(model.issues, L"virtual_base", base.name);
                    continue;
                }
                const ClassInfo* baseType = FindClass(base.name, module);
                if (!baseType) {
                    AddIssue(model.issues, L"external_base", base.name, true,
                             true);
                    continue;
                }
                const LONG baseOrigin = offsetKnown
                    ? PDBHeaderGenerator::ResolveOffset(base.offset, currentOffset)
                    : -1;
                collect(*baseType, baseOrigin, baseOrigin >= 0,
                        base.name.empty() ? baseName : base.name, true, depth + 1);
            }
        }

        for (const auto& member : current.members) {
            TypeLayoutMember layout;
            layout.name = member.name;
            layout.type = member.type;
            layout.typeRef = member.typeRef;
            layout.offset = offsetKnown
                ? PDBHeaderGenerator::ResolveOffset(member.offset, currentOffset)
                : -1;
            layout.size = member.typeSize;
            layout.alignment = member.typeAlignment;
            layout.access = member.access;
            layout.offsetKnown = !member.isStatic && layout.offset >= 0;
            layout.offsetReconstructed = member.offsetReconstructed;
            layout.sizeKnown = member.typeSizeKnown;
            layout.alignmentKnown = member.typeAlignmentKnown;
            layout.isStatic = member.isStatic;
            layout.isBitfield = member.isBitfield;
            layout.isAnonymous = member.isAnonymous;
            layout.unionGroup = member.unionGroup;
            layout.isUnionMember = member.isUnionMember;
            layout.anonymousGroup = member.anonymousGroup;
            layout.fromBaseClass = fromBase || member.fromBaseClass;
            layout.fromExpandedBase = fromBase;
            layout.baseClassName = fromBase ? baseName : member.baseClassName;
            layout.bitPosition = member.bitPosition;
            layout.bitSize = member.bitSize;
            layout.anonymousLayout = member.anonymousType;
            // Single-source the member classification. Static wins because it
            // has no instance layout; a base member is next because it explains
            // why the same field appears under a different owner; an anonymous
            // aggregate is next because it stands in for a nested type; then the
            // flattened union group; then bitfield; otherwise a plain field.
            if (member.isStatic) {
                layout.kind = MemberKind::Static;
            } else if (layout.fromBaseClass) {
                layout.kind = MemberKind::Base;
            } else if (member.anonymousType) {
                layout.kind = MemberKind::AnonymousAggregate;
            } else if (member.isUnionMember) {
                layout.kind = MemberKind::UnionGroupMember;
            } else if (member.isBitfield) {
                layout.kind = MemberKind::Bitfield;
            } else {
                layout.kind = MemberKind::Field;
            }
            model.members.push_back(std::move(layout));

            if (!member.isStatic && layout.offset < 0 && !member.anonymousType) {
                AddIssue(model.issues, L"offset_unknown", member.name);
            }
            if (member.offsetReconstructed) {
                AddIssue(model.issues, L"offset_reconstructed", member.name);
            }
            if (member.isBitfield) {
                AddIssue(model.issues, L"bitfield", member.name);
            }
            if (member.isAnonymous) {
                AddIssue(model.issues, L"anonymous_type", member.name, true);
            }
            InspectTypeRef(member.typeRef, module, model.issues);
        }

        active.erase({&source, currentOffset});
    };

    collect(type, 0, true, L"", false, 0);
    ClassifyGrade(model.issues, &model.grade);
    return model;
}
