#pragma once

#include "PDBData.h"
#include <string>
#include <vector>

enum class AbiChangeKind {
    TypeAdded,
    TypeRemoved,
    TypeSizeChanged,
    BaseChanged,
    MemberOverlapChanged,
    MemberAdded,
    MemberRemoved,
    MemberOffsetChanged,
    MemberSizeChanged,
    MemberTypeChanged,
    VirtualFunctionAdded,
    VirtualFunctionRemoved,
    VirtualFunctionIndexChanged,
    ReconstructionChanged
};

struct AbiChange {
    AbiChangeKind kind;
    std::wstring typeName;
    std::wstring detail;
    std::wstring before;
    std::wstring after;
    bool breaking = false;
};

struct AbiDiffResult {
    std::vector<AbiChange> changes;
    size_t breakingChanges = 0;
};

class AbiDiffer {
public:
    static AbiDiffResult Compare(const ModuleInfo& before, const ModuleInfo& after);
    static bool WriteJson(const AbiDiffResult& result, const std::wstring& filePath);
};
