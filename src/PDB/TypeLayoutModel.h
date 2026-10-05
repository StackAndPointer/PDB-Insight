#pragma once

#include "PDBData.h"
#include <string>
#include <vector>

// Quality grade for a reconstructed declaration. The grade describes how much
// of the original source-level type information survived into the text that
// PDB Insight can emit. It deliberately does not promise source recovery.
enum class ReconstructionGrade {
    Exact = 0,
    Partial,
    LayoutOnly,
    Unresolved
};

// Canonical classification of a layout member. Surfaces previously re-derived
// this from a bag of booleans (fromBaseClass / isAnonymous / isStatic / ...),
// which made it easy for header text, JSON, CSV, XML, and the GUI table to
// disagree about the same member. The kind is computed once in
// TypeLayoutModel::Build and consumed everywhere.
enum class MemberKind {
    Field = 0,
    Base,
    AnonymousAggregate,
    Bitfield,
    UnionGroupMember,
    Static
};

inline const wchar_t* MemberKindName(MemberKind kind) {
    switch (kind) {
    case MemberKind::Field: return L"field";
    case MemberKind::Base: return L"base";
    case MemberKind::AnonymousAggregate: return L"anonymous-aggregate";
    case MemberKind::Bitfield: return L"bitfield";
    case MemberKind::UnionGroupMember: return L"union-group-member";
    case MemberKind::Static: return L"static";
    }
    return L"field";
}

struct TypeLayoutMember {
    std::wstring name;
    std::wstring type;
    TypeRef typeRef;
    // Precedence: Static > Base > AnonymousAggregate > UnionGroupMember >
    // Bitfield > Field. A member can carry several of the underlying booleans,
    // so the single kind records the most structural classification.
    MemberKind kind = MemberKind::Field;
    LONG offset = -1;
    ULONGLONG size = 0;
    ULONGLONG alignment = 0;
    AccessType access = PDB_ACCESS_UNKNOWN;
    bool offsetKnown = false;
    bool offsetReconstructed = false;
    bool sizeKnown = false;
    bool alignmentKnown = false;
    bool isStatic = false;
    bool isBitfield = false;
    bool isAnonymous = false;
    unsigned int unionGroup = 0;
    // Member came from a DIA-flattened anonymous union.
    bool isUnionMember = false;
    unsigned int anonymousGroup = 0;
    bool fromBaseClass = false;
    bool fromExpandedBase = false;
    std::wstring baseClassName;
    DWORD bitPosition = 0;
    DWORD bitSize = 0;
    std::shared_ptr<ClassInfo> anonymousLayout;
};

struct TypeLayoutIssue {
    std::wstring code;
    std::wstring detail;
    // True when this issue prevents the emitted declaration from compiling.
    bool blocksCompile = false;
    // True when the issue is specifically an external dependency that could
    // compile once the caller supplies a declaration or include. Kept separate
    // from blocksCompile so consumers can tell "needs a header" apart from
    // "the PDB did not contain enough identity to spell the type".
    bool requiresExternalDeclaration = false;
};

struct TemplateInstanceInfo {
    bool isInstance = false;
    std::wstring baseName;
    std::vector<std::wstring> arguments;
};

// An enum does not have member layout, but it still needs the same
// "can this be compiled as-is" grading as a class: names and values can be
// complete, or the underlying type or a value name can be unknown.
struct EnumLayoutModel {
    std::wstring typeName;
    ULONGLONG size = 0;
    ReconstructionGrade grade = ReconstructionGrade::Exact;
    std::vector<TypeLayoutIssue> issues;
};

struct TypeLayoutModel {
    std::wstring typeName;
    std::wstring kind;
    ULONGLONG size = 0;
    ULONGLONG alignment = 0;
    bool alignmentKnown = false;
    TemplateInstanceInfo templateInfo;
    std::vector<BaseClassInfo> bases;
    std::vector<ClassInfo> nestedTypes;
    std::vector<TypeLayoutMember> members;
    std::vector<VirtualFunctionInfo> virtualFunctions;
    // Machine-readable presentation blocks. Text renderers can consume these
    // without re-deriving sections from ad-hoc string concatenation.
    std::vector<std::wstring> displaySections;
    ReconstructionGrade grade = ReconstructionGrade::Unresolved;
    std::vector<TypeLayoutIssue> issues;
    bool expandBaseClasses = false;
    bool flattenForC = false;
    // Placeholder emitted where template parameter / type identity is unknown.
    std::wstring templatePlaceholder = L"/* template-param */";

    static TypeLayoutModel Build(const ClassInfo& type,
                                 const ModuleInfo* module,
                                 bool expandBaseClasses,
                                 bool flattenForC);
    static EnumLayoutModel BuildEnum(const EnumInfo& type);
    static const wchar_t* GradeName(ReconstructionGrade grade);
};
