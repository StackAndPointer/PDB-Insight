#include "PDBCache.h"
#include "ConfigManager.h"
#include <windows.h>
#include <shlwapi.h>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <algorithm>
#include <sstream>
#include <filesystem>
#include <share.h>

#pragma comment(lib, "shlwapi.lib")

namespace {
constexpr uint32_t kCacheMagic = 0x43444250; // PBDC
constexpr uint32_t kCacheVersion = 6; // legacy snapshots
constexpr uint32_t kJournalVersion = 9;
constexpr uint32_t kMaxStringBytes = 64 * 1024 * 1024;
constexpr uint32_t kMaxCollection = 8 * 1024 * 1024;

template <typename T>
bool WritePod(std::ostream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
    return out.good();
}

template <typename T>
bool ReadPod(std::istream& in, T& value) {
    in.read(reinterpret_cast<char*>(&value), sizeof(T));
    return in.good();
}

// Do not allocate a whole collection based on an unverified count.
template<class T, class Read>
bool ReadRows(std::vector<T>& rows, uint32_t count, Read read) {
    if (count > kMaxCollection) return false;
    rows.clear();
    rows.reserve((std::min)(count, 64u));
    while (count--) if (!read(rows.emplace_back())) return false;
    return true;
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
bool PDBCache::WriteString(std::ostream& out, const std::wstring& value) {
    const uint32_t length = static_cast<uint32_t>(value.size());
    if (length > kMaxStringBytes / sizeof(wchar_t)) return false;
    if (!WritePod(out, length)) return false;
    if (length == 0) return true;
    out.write(reinterpret_cast<const char*>(value.data()),
              static_cast<std::streamsize>(length * sizeof(wchar_t)));
    return out.good();
}

bool PDBCache::ReadString(std::istream& in, std::wstring& value) {
    uint32_t length = 0;
    if (!ReadPod(in, length)) return false;
    if (length > kMaxStringBytes / sizeof(wchar_t)) return false;
    value.clear();
    while (value.size() < length) {
        const size_t start = value.size();
        const size_t chunk = (std::min)(size_t(length) - start, size_t(32768));
        value.resize(start + chunk);
        if (!in.read(reinterpret_cast<char*>(value.data() + start), chunk * sizeof(wchar_t)))
            return false;
    }
    return true;
}

bool PDBCache::WriteTypeRef(std::ostream& out, const TypeRef& value) {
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

bool PDBCache::ReadTypeRef(std::istream& in, TypeRef& value, int depth) {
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
    return ReadRows(value.functionParameters, parameterCount,
        [&](auto& p) { return ReadTypeRef(in, p, depth + 1); });
}

bool PDBCache::WriteParameter(std::ostream& out, const ParameterInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.type) &&
        WritePod(out, value.hasDefaultValue) && WriteTypeRef(out, value.typeRef);
}

bool PDBCache::ReadParameter(std::istream& in, ParameterInfo& value) {
    return ReadString(in, value.name) && ReadString(in, value.type) &&
        ReadPod(in, value.hasDefaultValue) && ReadTypeRef(in, value.typeRef);
}

bool PDBCache::WriteFunction(std::ostream& out, const FunctionInfo& value) {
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

bool PDBCache::ReadFunction(std::istream& in, FunctionInfo& value) {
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
    return ReadRows(value.parameters, parameterCount, [&](auto& p) { return ReadParameter(in, p); });
}

bool PDBCache::WriteVirtualFunction(std::ostream& out, const VirtualFunctionInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.returnType) &&
        WriteTypeRef(out, value.returnTypeRef) && WritePod(out, value.rva) &&
        WritePod(out, value.virtualAddress) && WritePod(out, value.vtableIndex) &&
        WritePod(out, value.access) && WritePod(out, value.isPure) &&
        WritePod(out, static_cast<uint32_t>(value.parameters.size())) &&
        std::all_of(value.parameters.begin(), value.parameters.end(),
            [&](const ParameterInfo& parameter) { return WriteParameter(out, parameter); });
}

bool PDBCache::ReadVirtualFunction(std::istream& in, VirtualFunctionInfo& value) {
    uint32_t parameterCount = 0;
    if (!(ReadString(in, value.name) && ReadString(in, value.returnType) &&
          ReadTypeRef(in, value.returnTypeRef) && ReadPod(in, value.rva) &&
          ReadPod(in, value.virtualAddress) && ReadPod(in, value.vtableIndex) &&
          ReadPod(in, value.access) && ReadPod(in, value.isPure) &&
          ReadPod(in, parameterCount))) {
        return false;
    }
    if (parameterCount > kMaxCollection) return false;
    return ReadRows(value.parameters, parameterCount, [&](auto& p) { return ReadParameter(in, p); });
}

bool PDBCache::WriteBase(std::ostream& out, const BaseClassInfo& value) {
    return WriteString(out, value.name) && WritePod(out, value.inheritanceType) &&
        WritePod(out, value.offset) && WritePod(out, value.access);
}

bool PDBCache::ReadBase(std::istream& in, BaseClassInfo& value) {
    return ReadString(in, value.name) && ReadPod(in, value.inheritanceType) &&
        ReadPod(in, value.offset) && ReadPod(in, value.access);
}

bool PDBCache::WriteMember(std::ostream& out, const MemberVariableInfo& value, int depth) {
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

bool PDBCache::ReadMember(std::istream& in, MemberVariableInfo& value, int depth) {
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
}

bool PDBCache::WriteClass(std::ostream& out, const ClassInfo& value, int depth) {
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

bool PDBCache::ReadClass(std::istream& in, ClassInfo& value, int depth) {
    if (depth > 32) return false;
    uint32_t baseCount = 0, memberCount = 0, virtualCount = 0;
    if (!(ReadString(in, value.name) && ReadPod(in, value.size) &&
          ReadPod(in, value.alignment) && ReadPod(in, value.alignmentKnown) &&
          ReadPod(in, value.isStruct) && ReadPod(in, value.isUnion) &&
          ReadPod(in, baseCount))) {
        return false;
    }
    uint32_t nestedCount = 0;
    return ReadRows(value.baseClasses, baseCount, [&](auto& b) { return ReadBase(in, b); }) &&
        ReadPod(in, memberCount) &&
        ReadRows(value.members, memberCount, [&](auto& m) { return ReadMember(in, m, depth + 1); }) &&
        ReadPod(in, nestedCount) &&
        ReadRows(value.nestedTypes, nestedCount, [&](auto& t) { return ReadClass(in, t, depth + 1); }) &&
        ReadPod(in, virtualCount) &&
        ReadRows(value.virtualFunctions, virtualCount, [&](auto& f) { return ReadVirtualFunction(in, f); });
}

bool PDBCache::WriteEnum(std::ostream& out, const EnumInfo& value) {
    if (!WriteString(out, value.name) || !WriteString(out, value.underlyingType)) return false;
    if (!WritePod(out, static_cast<uint32_t>(value.values.size()))) return false;
    for (const auto& item : value.values) {
        if (!WriteString(out, item.name) || !WritePod(out, item.value)) return false;
    }
    return out.good();
}

bool PDBCache::ReadEnum(std::istream& in, EnumInfo& value) {
    uint32_t count = 0;
    if (!ReadString(in, value.name) || !ReadString(in, value.underlyingType) ||
        !ReadPod(in, count) || count > kMaxCollection) {
        return false;
    }
    return ReadRows(value.values, count, [&](auto& item) {
        return ReadString(in, item.name) && ReadPod(in, item.value);
    });
}

bool PDBCache::WriteGlobal(std::ostream& out, const GlobalVariableInfo& value) {
    return WriteString(out, value.name) && WriteString(out, value.type) &&
        WritePod(out, value.rva) && WritePod(out, value.virtualAddress) &&
        WritePod(out, value.size) && WriteTypeRef(out, value.typeRef);
}

bool PDBCache::ReadGlobal(std::istream& in, GlobalVariableInfo& value) {
    return ReadString(in, value.name) && ReadString(in, value.type) &&
        ReadPod(in, value.rva) && ReadPod(in, value.virtualAddress) &&
        ReadPod(in, value.size) && ReadTypeRef(in, value.typeRef);
}

bool PDBCache::WriteTypeRefToStream(std::ostream& out, const TypeRef& value) {
    return PDBCache::WriteTypeRef(out, value);
}

bool PDBCache::ReadTypeRefFromStream(std::istream& in, TypeRef& value) {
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
    auto type = [&](auto& t) { return ReadClass(in, t); };
    if (!ReadRows(loaded.functions, functionCount, [&](auto& f) { return ReadFunction(in, f); }) ||
        !ReadPod(in, classCount) || !ReadRows(loaded.classes, classCount, type) ||
        !ReadPod(in, structCount) || !ReadRows(loaded.structs, structCount, type) ||
        !ReadPod(in, unionCount) || !ReadRows(loaded.unions, unionCount, type) ||
        !ReadPod(in, enumCount) || !ReadRows(loaded.enums, enumCount, [&](auto& e) { return ReadEnum(in, e); }) ||
        !ReadPod(in, globalCount) || !ReadRows(loaded.globalVariables, globalCount,
            [&](auto& g) { return ReadGlobal(in, g); })) return false;

    moduleInfo = std::move(loaded);
    // An explicit cache open has no PDB signature to compare against, so hand
    // the stored key back for --cache-status instead of reporting an empty one.
    if (loadedKey) *loadedKey = key;
    return true;
}

bool PDBCache::Save(const std::wstring& cachePath,
                    const std::wstring& key,
                    const ModuleInfo& moduleInfo) {
    for (const auto& fn : moduleInfo.functions) if (fn.location.reader) return false;
    for (auto group : {&moduleInfo.classes, &moduleInfo.structs, &moduleInfo.unions})
        for (const auto& row : *group) if (row.location.reader) return false;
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

namespace {
constexpr uint32_t kMaxFrame = 128 * 1024 * 1024;

uint32_t Checksum(unsigned stage, unsigned ordinal, const std::string& payload) {
    uint32_t hash = (2166136261u ^ stage) * 16777619u ^ ordinal;
    for (unsigned char byte : payload) hash = (hash ^ byte) * 16777619u;
    return hash;
}

void Project(ClassInfo& type, RecordLocation location) {
    type.location = std::move(location);
    type.storedMemberCount = type.members.size();
    std::vector<MemberVariableInfo>().swap(type.members);
    std::vector<ClassInfo>().swap(type.nestedTypes);
}

void Project(FunctionInfo& function, RecordLocation location) {
    function.location = std::move(location);
    std::vector<ParameterInfo>().swap(function.parameters);
    function.returnTypeRef = {};
}
}

bool PdbJournal::Open(const std::wstring& path, std::wstring& key, ModuleInfo& module,
                      const std::function<bool()>& cancelled) {
    auto reader = std::make_shared<PdbJournal>();
    reader->input.open(path, std::ios::binary, _SH_DENYWR);
    ModuleInfo loaded;
    if (!reader->Replay(key, loaded, false, cancelled) ||
        (loaded.functions.empty() && loaded.classes.empty() && loaded.structs.empty() &&
         loaded.unions.empty() && loaded.enums.empty() && loaded.globalVariables.empty())) return false;
    module = std::move(loaded);
    return true;
}

bool PdbJournal::Replay(std::wstring& key, ModuleInfo& module, bool partial,
                        const std::function<bool()>& cancelled) {
    uint32_t magic, version;
    std::wstring storedKey;
    if (!ReadPod(input, magic) || magic != kCacheMagic ||
        !ReadPod(input, version) || version != kJournalVersion ||
        !PDBCache::ReadString(input, storedKey) || (!key.empty() && storedKey != key) ||
        !PDBCache::ReadString(input, module.name)) return false;
    key = storedKey;
    end = input.tellg();
    input.seekg(0, std::ios::end);
    const auto fileSize = static_cast<ULONGLONG>(input.tellg());
    input.seekg(end);
    while (!cancelled || !cancelled()) {
        unsigned stage, ordinal, length, checksum;
        if (!ReadPod(input, stage) || !ReadPod(input, ordinal) ||
            !ReadPod(input, length) || !ReadPod(input, checksum) ||
            stage < last || stage > Complete || length > kMaxFrame) return partial;
        if (partial && stage >= Globals) return true;
        RecordLocation location{shared_from_this(), static_cast<ULONGLONG>(input.tellg())};
        if (location.offset > fileSize || length > fileSize - location.offset ||
            (stage < Globals && (!ordinal || (stage == last && ordinal <= position)))) return partial;
        std::string data(length, '\0');
        if (!input.read(data.data(), length) || Checksum(stage, ordinal, data) != checksum)
            return partial;
        std::istringstream record(data, std::ios::binary);
        if (stage == Complete) {
            return !length && input.peek() == EOF;
        } else if (stage == Types) {
            ClassInfo type;
            if (!PDBCache::ReadClass(record, type)) return false;
            Project(type, location);
            (type.isUnion ? module.unions : type.isStruct ? module.structs : module.classes)
                .push_back(std::move(type));
        } else if (stage == Functions || stage == Publics) {
            FunctionInfo function;
            if (!PDBCache::ReadFunction(record, function)) return false;
            Project(function, location);
            module.functions.push_back(std::move(function));
        } else if (stage == Globals) {
            if (!PDBCache::ReadGlobal(record, module.globalVariables.emplace_back())) return false;
        } else if (!PDBCache::ReadEnum(record, module.enums.emplace_back())) return false;
        if (record.peek() != EOF) return false;
        last = static_cast<Stage>(stage);
        position = ordinal;
        end = input.tellg();
    }
    return false;
}

PdbJournal::~PdbJournal() {
    if (output.is_open()) {
        if (!temporary && output.good()) Flush();
        output.close();
    }
    if (input.is_open()) input.close();
    if (temporary) {
        DeleteFileW(destination.c_str());
        if (writerLock != INVALID_HANDLE_VALUE) DeleteFileW((destination + L".part").c_str());
    }
    if (writerLock != INVALID_HANDLE_VALUE) CloseHandle(writerLock);
}

bool PdbJournal::BeginTemporary(const std::wstring& key, ModuleInfo& module,
                                const std::function<bool()>& cancelled) {
    wchar_t folder[MAX_PATH], path[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, folder);
    if (!n || n >= MAX_PATH || !GetTempFileNameW(folder, L"pdi", 0, path)) return false;
    temporary = true;
    return Begin(path, key, module, cancelled);
}

bool PdbJournal::Begin(const std::wstring& path, const std::wstring& key, ModuleInfo& module,
                       const std::function<bool()>& cancelled) {
    destination = path;
    const auto part = path + L".part";
    // Keep ownership across truncation, publication and opening the reader.
    writerLock = CreateFileW((part + L".lock").c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (writerLock == INVALID_HANDLE_VALUE) return false;
    input.open(part, std::ios::binary);
    std::wstring expected = key;
    ModuleInfo saved;
    const bool resume = Replay(expected, saved, true, cancelled);
    input.close();
    input.clear();
    if (cancelled && cancelled()) return false;
    if (!resume) {
        last = Functions;
        position = 0;
        end = 0;
    }
    if (resume) {
        std::error_code error;
        std::filesystem::resize_file(part, end, error);
        if (error) return false;
    }
    buffer.reserve(1024 * 1024);
    output.open(part, std::ios::binary | (resume ? std::ios::in : std::ios::trunc), _SH_DENYWR);
    if (!output) return false;
    if (resume) {
        if (!output.seekp(end)) return false;
        module = std::move(saved);
        return true;
    }
    if (!WritePod(output, kCacheMagic) || !WritePod(output, kJournalVersion) ||
        !PDBCache::WriteString(output, key) || !PDBCache::WriteString(output, module.name)) return false;
    end = output.tellp();
    return output.good();
}

bool PdbJournal::Flush() {
    if (!buffer.empty()) output.write(buffer.data(), buffer.size());
    output.flush();
    buffer.clear();
    pending = 0;
    return output.good();
}

bool PdbJournal::Write(Stage stage, unsigned ordinal, const std::string& data, ULONGLONG& offset) {
    if (data.size() > kMaxFrame) return false;
    const uint32_t header[] = {stage, ordinal, static_cast<uint32_t>(data.size()),
                               Checksum(stage, ordinal, data)};
    offset = end + sizeof(header);
    end = offset + data.size();
    buffer.append(reinterpret_cast<const char*>(header), sizeof(header));
    buffer.append(data);
    return (++pending < 128 && buffer.size() < 1024 * 1024) || Flush();
}

bool PdbJournal::Append(Stage stage, unsigned ordinal, FunctionInfo& row) {
    std::ostringstream record(std::ios::binary);
    ULONGLONG offset;
    if (!PDBCache::WriteFunction(record, row) || !Write(stage, ordinal, record.str(), offset))
        return false;
    Project(row, {shared_from_this(), offset});
    return true;
}

bool PdbJournal::Append(unsigned ordinal, ClassInfo& row) {
    std::ostringstream record(std::ios::binary);
    ULONGLONG offset;
    if (!PDBCache::WriteClass(record, row) || !Write(Types, ordinal, record.str(), offset))
        return false;
    Project(row, {shared_from_this(), offset});
    return true;
}

bool PdbJournal::Finish(const ModuleInfo& module, const std::function<bool()>& cancelled) {
    ULONGLONG offset;
    for (const auto& item : module.globalVariables) {
        if (cancelled && cancelled()) return false;
        std::ostringstream record(std::ios::binary);
        if (!PDBCache::WriteGlobal(record, item) || !Write(Globals, 0, record.str(), offset))
            return false;
    }
    for (const auto& item : module.enums) {
        if (cancelled && cancelled()) return false;
        std::ostringstream record(std::ios::binary);
        if (!PDBCache::WriteEnum(record, item) || !Write(Enums, 0, record.str(), offset))
            return false;
    }
    if (!Write(Complete, 0, {}, offset) || !Flush()) return false;
    output.close();
    const auto part = destination + L".part";
    if (!output || !MoveFileExW(part.c_str(), destination.c_str(),
                                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
    input.open(destination, std::ios::binary, _SH_DENYWR);
    CloseHandle(writerLock);
    writerLock = INVALID_HANDLE_VALUE;
    return input.good();
}

void PdbJournal::Read(ULONGLONG offset, ClassInfo& value) {
    std::lock_guard<std::mutex> guard(mutex);
    input.clear();
    input.seekg(offset);
    if (!PDBCache::ReadClass(input, value)) throw std::ios_base::failure("Cannot read cached type");
}

void PdbJournal::Read(ULONGLONG offset, FunctionInfo& value) {
    std::lock_guard<std::mutex> guard(mutex);
    input.clear();
    input.seekg(offset);
    if (!PDBCache::ReadFunction(input, value)) throw std::ios_base::failure("Cannot read cached function");
}
