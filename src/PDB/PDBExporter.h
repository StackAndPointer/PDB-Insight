#pragma once

#include "PDBData.h"
#include <string>

class PDBExporter {
public:
    static bool ExportToCSV(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false, const std::wstring& language = L"zh-CN");
    static bool ExportToXML(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false);
    static bool ExportToJson(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false);
    static bool ExportToIdl(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false);
    static bool ExportToRust(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false);
    static bool ExportToCSharp(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses = false);
    static bool ExportSymbolJsonSchema(const std::wstring& filePath);
    static bool ExportFunctionsToCSV(const std::vector<FunctionInfo>& functions, const std::wstring& filePath, const std::wstring& language = L"zh-CN");
    static bool ExportClassesToCSV(const std::vector<ClassInfo>& classes, const std::wstring& filePath, bool expandBaseClasses = false, const std::wstring& language = L"zh-CN", const ModuleInfo* moduleInfo = nullptr);
    static bool ExportGlobalVariablesToCSV(const std::vector<GlobalVariableInfo>& variables, const std::wstring& filePath, const std::wstring& language = L"zh-CN");
    static std::wstring EscapeJson(const std::wstring& str);
    static bool WriteUtf8File(const std::wstring& filePath, const std::wstring& content);

private:
    static std::wstring EscapeCSV(const std::wstring& str);
    static std::wstring EscapeXML(const std::wstring& str);
    static std::wstring SanitizeIdentifier(const std::wstring& name);
    static std::wstring MapTypeForRust(const std::wstring& type);
    static std::wstring MapTypeForCSharp(const std::wstring& type);
    static std::wstring MapTypeRefForRust(const TypeRef& type, bool annotateUnresolved = true);
    static std::wstring MapTypeRefForCSharp(const TypeRef& type, bool annotateUnresolved = true);
    static std::wstring GetCurrentDateTime();
    static const ClassInfo* FindClassInfo(const std::wstring& className, const ModuleInfo* moduleInfo);
};
