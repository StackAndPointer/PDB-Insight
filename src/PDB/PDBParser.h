#pragma once

#include "PDBData.h"
#include "dia2.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class PDBParser {
public:
    PDBParser();
    ~PDBParser();

    bool LoadPDB(const std::wstring& pdbPath);
    void Unload();
    bool IsLoaded() const { return m_pSession != nullptr; }

    ModuleInfo ParseModule();
    std::wstring GetPdbSignature() const { return m_pdbSignature; }

    std::wstring GetLastError() const { return m_lastError; }

    void SetProgressCallback(std::function<void(int, const std::wstring&)> callback) {
        m_progressCallback = std::move(callback);
    }

    void SetCancellationCallback(std::function<bool()> callback) {
        m_cancellationCallback = std::move(callback);
    }

    // Optional diagnostic hook used by CLI batch runs. Receives
    // "<stage>=<milliseconds>" fragments; never invoked unless set.
    void SetStageTimingCallback(std::function<void(const std::wstring&)> callback) {
        m_stageTimingCallback = std::move(callback);
    }

    bool WasCancelled() const { return m_cancelled; }

    // Controls whether nested UDTs are reconstructed inline. Disable it for
    // PDBs whose nested-type graph is too large or unreliable.
    void SetReconstructNestedTypes(bool enabled) { m_reconstructNestedTypes = enabled; }

    // Build the UDT inventory only. Records are named, sized, and classified,
    // but members, bases, vtables, and nested types are resolved later through
    // MaterializeType. This is the fast path used for large-PDB UI startup.
    // When classifyByUdtKind is false the global classes bucket keeps every
    // UDT (the historical --lazy-types listing); when true records are split
    // into classes/structs/unions exactly as the full parse does, which is
    // what the GUI tree needs so a row index maps to one inventory occurrence.
    ModuleInfo ParseModuleInventory(bool classifyByUdtKind = false);

    // Resolve the full record details for one inventory entry. DIA can expose
    // duplicate UDT records for templates and injected class names, so callers
    // address the record by name plus its 0-based occurrence in that inventory
    // group. Returns false when that occurrence does not exist.
    bool MaterializeType(const std::wstring& qualifiedName, ClassInfo& classInfo,
                         size_t occurrence = 0, bool byUdtKind = false);

    bool HasMaterializationIndex() const { return m_inventorySymbolsLoaded; }

    static std::wstring AccessTypeToString(AccessType access);
    static std::wstring CallingConventionToString(CallingConvention cc);
    static std::wstring GenerateFunctionSignature(const FunctionInfo& funcInfo);

private:
    bool Initialize();
    void Cleanup();
    bool OpenSession(const std::wstring& pdbPath, IDiaDataSource** dataSource,
                     IDiaSession** session, IDiaSymbol** globalScope,
                     std::wstring* errorMessage) const;
    bool IsCancelled();
    bool ReportProgress(int percent, const std::wstring& message);
    void ReportStageTiming(const wchar_t* stage, ULONGLONG milliseconds);

    void ParseFunctions(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo);
    void RenderFunctionSignatures(ModuleInfo& moduleInfo);
    void ParseUdtSymbols(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo);
    void ParseUdtInventory(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo,
                           bool classifyByUdtKind);
    void ParseUdtSymbolsSingleSession(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo);
    void ParseEnums(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo);
    void ParseGlobalVariables(IDiaSymbol* pGlobal, ModuleInfo& moduleInfo);
    void ParseClassDetails(IDiaSymbol* pClass, ClassInfo& classInfo);
    void ParseNestedTypes(IDiaSymbol* pClass, ClassInfo& classInfo, int depth = 0);
    void ParseMemberVariables(IDiaSymbol* owner, std::vector<MemberVariableInfo>& members,
                              int depth = 0, bool ownerIsUnion = false,
                              unsigned int anonymousGroup = 0);
    void ReconstructMemberOffsetsIfNeeded(std::vector<MemberVariableInfo>& members,
                                          bool ownerIsUnion);
    static void DetectFlattenedAnonymousUnionMembers(
        std::vector<MemberVariableInfo>& members, bool ownerIsUnion);
    void ParseFunctionDetails(IDiaSymbol* pFunction, FunctionInfo& funcInfo);
    void ParseParameters(IDiaSymbol* pFunction, std::vector<ParameterInfo>& params);
    TypeRef BuildTypeRef(IDiaSymbol* pType, int depth = 0);
    ULONGLONG InferTypeAlignment(IDiaSymbol* pType, ULONGLONG typeSize) const;
    void DeriveClassAlignment(ClassInfo& classInfo) const;
    bool IsAnonymousTypeName(const std::wstring& name) const;
    std::wstring GetSymbolName(IDiaSymbol* pSymbol);
    std::wstring GetUndecoratedName(IDiaSymbol* pSymbol);
    std::wstring GetTypeName(IDiaSymbol* pType);
    CallingConvention GetCallingConvention(DWORD cc);
    AccessType GetAccessType(DWORD access);

    IDiaDataSource* m_pDataSource;
    IDiaSession* m_pSession;
    IDiaSymbol* m_pGlobal;
    std::wstring m_pdbPath;
    std::wstring m_pdbSignature;
    std::wstring m_lastError;
    std::function<void(int, const std::wstring&)> m_progressCallback;
    std::function<bool()> m_cancellationCallback;
    std::function<void(const std::wstring&)> m_stageTimingCallback;
    std::map<std::wstring, std::vector<IDiaSymbol*>> m_inventorySymbols;
    bool m_inventorySymbolsLoaded = false;
    bool m_cancelled = false;
    bool m_reconstructNestedTypes = true;
    bool m_comInitialized = false;
};
