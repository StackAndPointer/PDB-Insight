#pragma once

#include "PDBData.h"
#include <fstream>
#include <functional>
#include <mutex>
#include <string>

class PDBCache {
public:
    static bool IsEnabled();
    static std::wstring ComputeKey(const std::wstring& pdbPath);
    static std::wstring ComposeKey(const std::wstring& identity,
                                   const std::wstring& pdbPath);
    static std::wstring GetDefaultCachePath(const std::wstring& pdbPath);
    // True when the path names a cache file rather than a PDB. The suffix
    // lengths are compared through a single helper so the .pdbcache (9
    // characters) and .cache cases cannot drift apart across call sites.
    static bool IsCacheFilePath(const std::wstring& path);
    static bool Load(const std::wstring& cachePath,
                     const std::wstring& expectedKey,
                     ModuleInfo& moduleInfo,
                     std::wstring* loadedKey = nullptr);
    static bool Save(const std::wstring& cachePath,
                     const std::wstring& key,
                     const ModuleInfo& moduleInfo);
    static bool WriteTypeRefToStream(std::ostream& out, const TypeRef& value);
    static bool ReadTypeRefFromStream(std::istream& in, TypeRef& value);

private:
    friend class PdbJournal;
    static bool WriteString(std::ostream& out, const std::wstring& value);
    static bool ReadString(std::istream& in, std::wstring& value);
    static bool WriteTypeRef(std::ostream& out, const TypeRef& value);
    static bool ReadTypeRef(std::istream& in, TypeRef& value, int depth = 0);
    static bool WriteParameter(std::ostream& out, const ParameterInfo& value);
    static bool ReadParameter(std::istream& in, ParameterInfo& value);
    static bool WriteFunction(std::ostream& out, const FunctionInfo& value);
    static bool ReadFunction(std::istream& in, FunctionInfo& value);
    static bool WriteVirtualFunction(std::ostream& out, const VirtualFunctionInfo& value);
    static bool ReadVirtualFunction(std::istream& in, VirtualFunctionInfo& value);
    static bool WriteMember(std::ostream& out, const MemberVariableInfo& value, int depth = 0);
    static bool ReadMember(std::istream& in, MemberVariableInfo& value, int depth = 0);
    static bool WriteBase(std::ostream& out, const BaseClassInfo& value);
    static bool ReadBase(std::istream& in, BaseClassInfo& value);
    static bool WriteClass(std::ostream& out, const ClassInfo& value, int depth = 0);
    static bool ReadClass(std::istream& in, ClassInfo& value, int depth = 0);
    static bool WriteEnum(std::ostream& out, const EnumInfo& value);
    static bool ReadEnum(std::istream& in, EnumInfo& value);
    static bool WriteGlobal(std::ostream& out, const GlobalVariableInfo& value);
    static bool ReadGlobal(std::istream& in, GlobalVariableInfo& value);
};

// Append-only during the DIA walk. Only a sealed journal can be used without
// the original PDB. The ordinal includes skipped (e.g. anonymous) DIA rows.
class PdbJournal final : public RecordReader, public std::enable_shared_from_this<PdbJournal> {
public:
    enum Stage : unsigned { Functions = 1, Publics, Types, Globals, Enums, Complete };
    ~PdbJournal() override;
    static bool Open(const std::wstring& path, std::wstring& key, ModuleInfo& module,
                     const std::function<bool()>& cancelled = {});
    bool Begin(const std::wstring& path, const std::wstring& key, ModuleInfo& module,
               const std::function<bool()>& cancelled);
    bool BeginTemporary(const std::wstring& key, ModuleInfo& module,
                        const std::function<bool()>& cancelled);
    bool Append(Stage stage, unsigned ordinal, FunctionInfo& row);
    bool Append(unsigned ordinal, ClassInfo& row);
    bool Finish(const ModuleInfo& module, const std::function<bool()>& cancelled);
    unsigned ResumeAt(Stage stage) const { return stage == last ? position : 0; }
    bool Done(Stage stage) const { return stage < last; }
    void Read(ULONGLONG offset, ClassInfo& value) override;
    void Read(ULONGLONG offset, FunctionInfo& value) override;

private:
    bool Replay(std::wstring& key, ModuleInfo& module, bool partial,
                const std::function<bool()>& cancelled);
    bool Write(Stage stage, unsigned ordinal, const std::string& data, ULONGLONG& offset);
    bool Flush();
    std::mutex mutex;
    HANDLE writerLock = INVALID_HANDLE_VALUE;
    bool temporary = false;
    std::string buffer;
    std::ifstream input;
    std::ofstream output;
    std::wstring destination;
    Stage last = Functions;
    unsigned position = 0;
    unsigned pending = 0;
    ULONGLONG end = 0;
};
