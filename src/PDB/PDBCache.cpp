#include "PDBCache.h"
#include "ConfigManager.h"
#include <windows.h>
#include <shlwapi.h>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <algorithm>

#pragma comment(lib, "shlwapi.lib")

namespace {
constexpr uint32_t kCacheMagic = 0x43444250; // PBDC
constexpr uint32_t kCacheVersion = 6;
constexpr uint32_t kMaxStringBytes = 64 * 1024 * 1024;
constexpr uint32_t kMaxCollection = 8 * 1024 * 1024;

template <typename T>
bool WritePod(std::ofstream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
    return out.good();
}

template <typename T>
bool ReadPod(std::ifstream& in, T& value) {
    in.read(reinterpret_cast<char*>(&value), sizeof(T));
    return in.good();
}

bool EndsWithNoCase(const std::wstring& text, const wchar_t* suffix) {
    const size_t suffixLength = wcslen(suffix);
    return text.size() >= suffixLength &&
        _wcsicmp(text.c_str() + text.size() - suffixLength, suffix) == 0;
}

std::wstring FormatHex(uint64_t value) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%016llX", static_cast<unsigned long long>(value));
    return buffer;
}
}

bool PDBCache::IsEnabled() {
    return ConfigManager::GetInstance().GetParseCacheEnabled();
}

std::wstring PDBCache::ComputeKey(const std::wstring& pdbPath) {
    WIN32_FILE_ATTRIBUTE_DATA fileInfo{};
    uint64_t size = 0;
    uint64_t writeTime = 0;
    if (GetFileAttributesExW(pdbPath.c_str(), GetFileExInfoStandard, &fileInfo)) {
        size = (static_cast<uint64_t>(fileInfo.nFileSizeHigh) << 32) | fileInfo.nFileSizeLow;
        writeTime = (static_cast<uint64_t>(fileInfo.ftLastWriteTime.dwHighDateTime) << 32) |
                    fileInfo.ftLastWriteTime.dwLowDateTime;
    }
    return ComposeKey(FormatHex(size) + L":" + FormatHex(writeTime), pdbPath);
}

std::wstring PDBCache::ComposeKey(const std::wstring& identity,
                                  const std::wstring& pdbPath) {
    return identity + L":" + pdbPath;
}

std::wstring PDBCache::GetDefaultCachePath(const std::wstring& pdbPath) {
    if (pdbPath.empty()) return L"";
    return pdbPath + L".pdbcache";
}

bool PDBCache::IsCacheFilePath(const std::wstring& path) {
    // Compare the suffix text instead of a hard-coded character count: a
    // mis-sized slice silently turned every cache path into a PDB path.
    return EndsWithNoCase(path, L".pdbcache") || EndsWithNoCase(path, L".cache");
}
bool PDBCache::WriteString(std::ofstream& out, const std::wstring& value) {
    const uint32_t length = static_cast<uint32_t>(value.size());
    if (length > kMaxStringBytes / sizeof(wchar_t)) return false;
    if (!WritePod(out, length)) return false;
    if (length == 0) return true;
    out.write(reinterpret_cast<const char*>(value.data()),
              static_cast<std::streamsize>(length * sizeof(wchar_t)));
    return out.good();
}

bool PDBCache::ReadString(std::ifstream& in, std::wstring& value) {
    uint32_t length = 0;
    if (!ReadPod(in, length)) return false;
    if (length > kMaxStringBytes / sizeof(wchar_t)) return false;
    value.assign(length, L'\0');
    if (length == 0) return true;
    in.read(reinterpret_cast<char*>(value.data()),
            static_cast<std::streamsize>(length * sizeof(wchar_t)));
    return in.good();
}

bool PDBCache::WriteTypeRef(std::ofstream& out, const TypeRef& value) {
    if (!WritePod(out, value.kind) || !WriteString(out, value.name)) return false;
    if (!WritePod(out, value.arrayCount) || !WritePod(out, value.hasKnownArrayCount)) return false;
    if (!WritePod(out, value.isConst) || !WritePod(out, value.isVolatile) ||
        !WritePod(out, value.isRValueReference) || !WritePod(out, value.isVariadic) ||
        !WritePod(out, value.callingConvention) ||
        !WritePod(out, value.isUnresolved)) return false;
    const uint8_t hasChild = value.child ? 1 : 0;
    if (!WritePod(out, hasChild)) return false;
    if (hasChild && !WriteTypeRef(out, *value.child)) return false;
    const uint32_t parameterCount = static_cast<uint32_t>(value.functionParameters.size());
    if (!WritePod(out, parameterCount)) return false;
    for (const auto& parameter : value.functionParameters) {
        if (!WriteTypeRef(out, parameter)) return false;
    }
    return out.good();
}

bool PDBCache::ReadTypeRef(std::ifstream& in, TypeRef& value, int depth) {
    value.isUnresolved = false;
    if (depth > 64) return false;
    if (!ReadPod(in, value.kind) || !ReadString(in, value.name)) return false;
    if (!ReadPod(in, value.arrayCount) || !ReadPod(in, value.hasKnownArrayCount)) return false;
    if (!ReadPod(in, value.isConst) || !ReadPod(in, value.isVolatile) ||
        !ReadPod(in, value.isRValueReference) || !ReadPod(in, value.isVariadic) ||
        !ReadPod(in, value.callingConvention) ||
        !ReadPod(in, value.isUnresolved)) return false;
    uint8_t hasChild = 0;
    if (!ReadPod(in, hasChild)) return false;
    if (hasChild) {
        value.child = std::make_shared<TypeRef>();
        if (!ReadTypeRef(in, *value.child, depth + 1)) return false;
    }
    uint32_t parameterCount = 0;
    if (!ReadPod(in, parameterCount) || parameterCount > kMaxCollection) return false;
    value.functionParameters.resize(parameterCount);
    for (auto& parameter : value.functionParameters) {
        if (!ReadTypeRef(in, parameter, depth + 1)) return false;
    }
    return in.good();
}

bool PDBCache::WriteParameter(std::ofstream& out, const ParameterInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.type) &&
        WritePod(out, value.hasDefaultValue) && WriteTypeRef(out, value.typeRef);
}

bool PDBCache::ReadParameter(std::ifstream& in, ParameterInfo& value) {
    return ReadString(in, value.name) && ReadString(in, value.type) &&
        ReadPod(in, value.hasDefaultValue) && ReadTypeRef(in, value.typeRef);
}

bool PDBCache::WriteFunction(std::ofstream& out, const FunctionInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.undecoratedName) &&
        WriteString(out, value.displaySignature) && WriteString(out, value.returnType) &&
        WriteTypeRef(out, value.returnTypeRef) && WritePod(out, value.callingConvention) &&
        WritePod(out, value.rva) && WritePod(out, value.virtualAddress) &&
        WritePod(out, value.size) && WritePod(out, value.isStatic) &&
        WritePod(out, value.isVirtual) && WritePod(out, value.isMemberFunction) &&
        WriteString(out, value.className) &&
        WritePod(out, static_cast<uint32_t>(value.parameters.size())) &&
        std::all_of(value.parameters.begin(), value.parameters.end(),
            [&](const ParameterInfo& parameter) { return WriteParameter(out, parameter); });
}

bool PDBCache::ReadFunction(std::ifstream& in, FunctionInfo& value) {
    uint32_t parameterCount = 0;
    if (!(ReadString(in, value.name) && ReadString(in, value.undecoratedName) &&
          ReadString(in, value.displaySignature) && ReadString(in, value.returnType) &&
          ReadTypeRef(in, value.returnTypeRef) && ReadPod(in, value.callingConvention) &&
          ReadPod(in, value.rva) && ReadPod(in, value.virtualAddress) &&
          ReadPod(in, value.size) && ReadPod(in, value.isStatic) &&
          ReadPod(in, value.isVirtual) && ReadPod(in, value.isMemberFunction) &&
          ReadString(in, value.className) && ReadPod(in, parameterCount))) {
        return false;
    }
    if (parameterCount > kMaxCollection) return false;
    value.parameters.resize(parameterCount);
    for (auto& parameter : value.parameters) {
        if (!ReadParameter(in, parameter)) return false;
    }
    return true;
}bool PDBCache::WriteVirtualFunction(std::ofstream& out, const VirtualFunctionInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.returnType) &&
        WriteTypeRef(out, value.returnTypeRef) && WritePod(out, value.rva) &&
        WritePod(out, value.virtualAddress) && WritePod(out, value.vtableIndex) &&
        WritePod(out, value.access) && WritePod(out, value.isPure) &&
        WritePod(out, static_cast<uint32_t>(value.parameters.size())) &&
        std::all_of(value.parameters.begin(), value.parameters.end(),
            [&](const ParameterInfo& parameter) { return WriteParameter(out, parameter); });
}

bool PDBCache::ReadVirtualFunction(std::ifstream& in, VirtualFunctionInfo& value) {
    uint32_t parameterCount = 0;
    if (!(ReadString(in, value.name) && ReadString(in, value.returnType) &&
          ReadTypeRef(in, value.returnTypeRef) && ReadPod(in, value.rva) &&
          ReadPod(in, value.virtualAddress) && ReadPod(in, value.vtableIndex) &&
          ReadPod(in, value.access) && ReadPod(in, value.isPure) &&
          ReadPod(in, parameterCount))) {
        return false;
    }
    if (parameterCount > kMaxCollection) return false;
    value.parameters.resize(parameterCount);
    for (auto& parameter : value.parameters) {
        if (!ReadParameter(in, parameter)) return false;
    }
    return true;
}

bool PDBCache::WriteBase(std::ofstream& out, const BaseClassInfo& value) {
    return WriteString(out, value.name) && WritePod(out, value.inheritanceType) &&
        WritePod(out, value.offset) && WritePod(out, value.access);
}

bool PDBCache::ReadBase(std::ifstream& in, BaseClassInfo& value) {
    return ReadString(in, value.name) && ReadPod(in, value.inheritanceType) &&
        ReadPod(in, value.offset) && ReadPod(in, value.access);
}

bool PDBCache::WriteMember(std::ofstream& out, const MemberVariableInfo& value, int depth) {
    if (depth > 32) return false;
    const uint8_t hasAnonymous = value.anonymousType ? 1 : 0;
    return WriteString(out, value.name) && WriteString(out, value.type) &&
        WritePod(out, value.offset) && WritePod(out, value.typeSize) &&
        WritePod(out, value.typeAlignment) && WritePod(out, value.isStatic) &&
        WritePod(out, value.offsetReconstructed) && WritePod(out, value.access) &&
        WritePod(out, value.bitPosition) && WritePod(out, value.bitSize) &&
        WriteTypeRef(out, value.typeRef) && WriteString(out, value.baseClassName) &&
        WritePod(out, value.fromBaseClass) && WritePod(out, value.typeSizeKnown) &&
        WritePod(out, value.typeAlignmentKnown) && WritePod(out, value.isBitfield) &&
        WritePod(out, value.isAnonymous) && WritePod(out, hasAnonymous) &&
        WritePod(out, value.unionGroup) && WritePod(out, value.isUnionMember) &&
        (!hasAnonymous || WriteClass(out, *value.anonymousType, depth + 1));
}

bool PDBCache::ReadMember(std::ifstream& in, MemberVariableInfo& value, int depth) {
    if (depth > 32) return false;
    uint8_t hasAnonymous = 0;
    if (!(ReadString(in, value.name) && ReadString(in, value.type) &&
          ReadPod(in, value.offset) && ReadPod(in, value.typeSize) &&
          ReadPod(in, value.typeAlignment) && ReadPod(in, value.isStatic) &&
          ReadPod(in, value.offsetReconstructed) && ReadPod(in, value.access) &&
          ReadPod(in, value.bitPosition) && ReadPod(in, value.bitSize) &&
          ReadTypeRef(in, value.typeRef) && ReadString(in, value.baseClassName) &&
          ReadPod(in, value.fromBaseClass) && ReadPod(in, value.typeSizeKnown) &&
          ReadPod(in, value.typeAlignmentKnown) && ReadPod(in, value.isBitfield) &&
          ReadPod(in, value.isAnonymous) && ReadPod(in, hasAnonymous) &&
          ReadPod(in, value.unionGroup) && ReadPod(in, value.isUnionMember))) {
        return false;
    }
    if (hasAnonymous) {
        value.anonymousType = std::make_shared<ClassInfo>();
        if (!ReadClass(in, *value.anonymousType, depth + 1)) return false;
    }
    return true;
}bool PDBCache::WriteClass(std::ofstream& out, const ClassInfo& value, int depth) {
    if (depth > 32) return false;
    if (!WriteString(out, value.name) || !WritePod(out, value.size) ||
        !WritePod(out, value.alignment) || !WritePod(out, value.alignmentKnown) ||
        !WritePod(out, value.isStruct) || !WritePod(out, value.isUnion)) {
        return false;
    }
    if (!WritePod(out, static_cast<uint32_t>(value.baseClasses.size()))) return false;
    for (const auto& base : value.baseClasses) if (!WriteBase(out, base)) return false;
    if (!WritePod(out, static_cast<uint32_t>(value.members.size()))) return false;
    for (const auto& member : value.members) if (!WriteMember(out, member, depth + 1)) return false;
    if (!WritePod(out, static_cast<uint32_t>(value.nestedTypes.size()))) return false;
    for (const auto& nested : value.nestedTypes) {
        if (!WriteClass(out, nested, depth + 1)) return false;
    }
    if (!WritePod(out, static_cast<uint32_t>(value.virtualFunctions.size()))) return false;
    for (const auto& function : value.virtualFunctions) {
        if (!WriteVirtualFunction(out, function)) return false;
    }
    return out.good();
}

bool PDBCache::ReadClass(std::ifstream& in, ClassInfo& value, int depth) {
    if (depth > 32) return false;
    uint32_t baseCount = 0, memberCount = 0, virtualCount = 0;
    if (!(ReadString(in, value.name) && ReadPod(in, value.size) &&
          ReadPod(in, value.alignment) && ReadPod(in, value.alignmentKnown) &&
          ReadPod(in, value.isStruct) && ReadPod(in, value.isUnion) &&
          ReadPod(in, baseCount))) {
        return false;
    }
    if (baseCount > kMaxCollection) return false;
    value.baseClasses.resize(baseCount);
    for (auto& base : value.baseClasses) if (!ReadBase(in, base)) return false;
    if (!ReadPod(in, memberCount) || memberCount > kMaxCollection) return false;
    value.members.resize(memberCount);
    for (auto& member : value.members) if (!ReadMember(in, member, depth + 1)) return false;
    uint32_t nestedCount = 0;
    if (!ReadPod(in, nestedCount) || nestedCount > kMaxCollection) return false;
    value.nestedTypes.resize(nestedCount);
    for (auto& nested : value.nestedTypes) if (!ReadClass(in, nested, depth + 1)) return false;
    if (!ReadPod(in, virtualCount) || virtualCount > kMaxCollection) return false;
    value.virtualFunctions.resize(virtualCount);
    for (auto& function : value.virtualFunctions) {
        if (!ReadVirtualFunction(in, function)) return false;
    }
    return true;
}

bool PDBCache::WriteEnum(std::ofstream& out, const EnumInfo& value) {
    if (!WriteString(out, value.name) || !WriteString(out, value.underlyingType)) return false;
    if (!WritePod(out, static_cast<uint32_t>(value.values.size()))) return false;
    for (const auto& item : value.values) {
        if (!WriteString(out, item.name) || !WritePod(out, item.value)) return false;
    }
    return out.good();
}

bool PDBCache::ReadEnum(std::ifstream& in, EnumInfo& value) {
    uint32_t count = 0;
    if (!ReadString(in, value.name) || !ReadString(in, value.underlyingType) ||
        !ReadPod(in, count) || count > kMaxCollection) {
        return false;
    }
    value.values.resize(count);
    for (auto& item : value.values) {
        if (!ReadString(in, item.name) || !ReadPod(in, item.value)) return false;
    }
    return true;
}

bool PDBCache::WriteGlobal(std::ofstream& out, const GlobalVariableInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.type) &&
        WritePod(out, value.rva) && WritePod(out, value.virtualAddress) &&
        WritePod(out, value.size) && WriteTypeRef(out, value.typeRef);
}

bool PDBCache::ReadGlobal(std::ifstream& in, GlobalVariableInfo& value) {
    return ReadString(in, value.name) && ReadString(in, value.type) &&
        ReadPod(in, value.rva) && ReadPod(in, value.virtualAddress) &&
        ReadPod(in, value.size) && ReadTypeRef(in, value.typeRef);
}

bool PDBCache::WriteTypeRefToStream(std::ofstream& out, const TypeRef& value) {
    return PDBCache::WriteTypeRef(out, value);
}

bool PDBCache::ReadTypeRefFromStream(std::ifstream& in, TypeRef& value) {
    return PDBCache::ReadTypeRef(in, value);
}

bool PDBCache::Load(const std::wstring& cachePath,
                    const std::wstring& expectedKey,
                    ModuleInfo& moduleInfo,
                    std::wstring* loadedKey) {
    std::ifstream in(cachePath, std::ios::binary);
    if (!in.is_open()) return false;

    uint32_t magic = 0, version = 0;
    std::wstring key;
    if (!ReadPod(in, magic) || !ReadPod(in, version) || magic != kCacheMagic ||
        version != kCacheVersion || !ReadString(in, key) ||
        (!expectedKey.empty() && key != expectedKey)) {
        return false;
    }

    ModuleInfo loaded;
    uint32_t functionCount = 0, classCount = 0, structCount = 0, unionCount = 0;
    uint32_t enumCount = 0, globalCount = 0;
    if (!(ReadString(in, loaded.name) && ReadString(in, loaded.pdbFileName) &&
          ReadPod(in, functionCount) && functionCount <= kMaxCollection)) {
        return false;
    }
    loaded.functions.resize(functionCount);
    for (auto& function : loaded.functions) if (!ReadFunction(in, function)) return false;
    if (!ReadPod(in, classCount) || classCount > kMaxCollection) return false;
    loaded.classes.resize(classCount);
    for (auto& type : loaded.classes) if (!ReadClass(in, type)) return false;
    if (!ReadPod(in, structCount) || structCount > kMaxCollection) return false;
    loaded.structs.resize(structCount);
    for (auto& type : loaded.structs) if (!ReadClass(in, type)) return false;
    if (!ReadPod(in, unionCount) || unionCount > kMaxCollection) return false;
    loaded.unions.resize(unionCount);
    for (auto& type : loaded.unions) if (!ReadClass(in, type)) return false;
    if (!ReadPod(in, enumCount) || enumCount > kMaxCollection) return false;
    loaded.enums.resize(enumCount);
    for (auto& item : loaded.enums) if (!ReadEnum(in, item)) return false;
    if (!ReadPod(in, globalCount) || globalCount > kMaxCollection) return false;
    loaded.globalVariables.resize(globalCount);
    for (auto& item : loaded.globalVariables) if (!ReadGlobal(in, item)) return false;

    moduleInfo = std::move(loaded);
    // An explicit cache open has no PDB signature to compare against, so hand
    // the stored key back for --cache-status instead of reporting an empty one.
    if (loadedKey) *loadedKey = key;
    return true;
}

bool PDBCache::Save(const std::wstring& cachePath,
                    const std::wstring& key,
                    const ModuleInfo& moduleInfo) {
    std::ofstream out(cachePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    if (!WritePod(out, kCacheMagic) || !WritePod(out, kCacheVersion) ||
        !WriteString(out, key) || !WriteString(out, moduleInfo.name) ||
        !WriteString(out, moduleInfo.pdbFileName)) {
        return false;
    }
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.functions.size()))) return false;
    for (const auto& function : moduleInfo.functions) if (!WriteFunction(out, function)) return false;
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.classes.size()))) return false;
    for (const auto& type : moduleInfo.classes) if (!WriteClass(out, type)) return false;
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.structs.size()))) return false;
    for (const auto& type : moduleInfo.structs) if (!WriteClass(out, type)) return false;
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.unions.size()))) return false;
    for (const auto& type : moduleInfo.unions) if (!WriteClass(out, type)) return false;
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.enums.size()))) return false;
    for (const auto& item : moduleInfo.enums) if (!WriteEnum(out, item)) return false;
    if (!WritePod(out, static_cast<uint32_t>(moduleInfo.globalVariables.size()))) return false;
    for (const auto& item : moduleInfo.globalVariables) if (!WriteGlobal(out, item)) return false;
    return out.good();
}
