#pragma once

#include "PDBData.h"
#include <fstream>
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
    static bool WriteTypeRefToStream(std::ofstream& out, const TypeRef& value);
    static bool ReadTypeRefFromStream(std::ifstream& in, TypeRef& value);

private:
    static bool WriteString(std::ofstream& out, const std::wstring& value);
    static bool ReadString(std::ifstream& in, std::wstring& value);
    static bool WriteTypeRef(std::ofstream& out, const TypeRef& value);
    static bool ReadTypeRef(std::ifstream& in, TypeRef& value, int depth = 0);
    static bool WriteParameter(std::ofstream& out, const ParameterInfo& value);
    static bool ReadParameter(std::ifstream& in, ParameterInfo& value);
    static bool WriteFunction(std::ofstream& out, const FunctionInfo& value);
    static bool ReadFunction(std::ifstream& in, FunctionInfo& value);
    static bool WriteVirtualFunction(std::ofstream& out, const VirtualFunctionInfo& value);
    static bool ReadVirtualFunction(std::ifstream& in, VirtualFunctionInfo& value);
    static bool WriteMember(std::ofstream& out, const MemberVariableInfo& value, int depth = 0);
    static bool ReadMember(std::ifstream& in, MemberVariableInfo& value, int depth = 0);
    static bool WriteBase(std::ofstream& out, const BaseClassInfo& value);
    static bool ReadBase(std::ifstream& in, BaseClassInfo& value);
    static bool WriteClass(std::ofstream& out, const ClassInfo& value, int depth = 0);
    static bool ReadClass(std::ifstream& in, ClassInfo& value, int depth = 0);
    static bool WriteEnum(std::ofstream& out, const EnumInfo& value);
    static bool ReadEnum(std::ifstream& in, EnumInfo& value);
    static bool WriteGlobal(std::ofstream& out, const GlobalVariableInfo& value);
    static bool ReadGlobal(std::ifstream& in, GlobalVariableInfo& value);
};
