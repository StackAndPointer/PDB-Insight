#pragma once

#include "PDBData.h"
#include <string>
#include <vector>


struct HeaderRenderPlan {
    std::wstring text;
    std::vector<SyntaxSpan> spans;
    // Names that the caller knows are types or functions because they came from
    // parsed PDB records rather than from the rendered text. Supplying these
    // lets the span builder classify semantically instead of re-parsing the
    // header and guessing from spelling.
    std::vector<std::wstring> knownTypeNames;
    std::vector<std::wstring> knownFunctionNames;
    std::wstring faceName;
    int fontHeight = 0;
    int fontWeight = FW_NORMAL;
    UINT charSet = DEFAULT_CHARSET;
    COLORREF defaultColor = RGB(0, 0, 0);
};

HeaderRenderPlan BuildHeaderRenderPlan(const std::wstring& sourceText);
// Build a render plan whose spans are classified with semantic hints taken
// from the parsed record that produced the header text.
HeaderRenderPlan BuildHeaderRenderPlan(const std::wstring& sourceText,
                                       const std::vector<std::wstring>& knownTypeNames,
                                       const std::vector<std::wstring>& knownFunctionNames);
// Collect the type and function names that the given record contributes to its
// rendered header, so the header view can classify those names from the parsed
// model instead of guessing from the text.
void CollectHeaderSyntaxHints(const ClassInfo& type,
                              const ModuleInfo* module,
                              std::vector<std::wstring>& typeNames,
                              std::vector<std::wstring>& functionNames);
// Hint collectors for the non-UDT tree items. They behave like the class
// collector so the plain-text fallback heuristic is only used when the parsed
// record is unavailable.
void CollectEnumSyntaxHints(const EnumInfo& type,
                            std::vector<std::wstring>& typeNames,
                            std::vector<std::wstring>& functionNames);
void CollectFunctionSyntaxHints(const FunctionInfo& func,
                                std::vector<std::wstring>& typeNames,
                                std::vector<std::wstring>& functionNames);
void CollectGlobalSyntaxHints(const GlobalVariableInfo& var,
                              std::vector<std::wstring>& typeNames,
                              std::vector<std::wstring>& functionNames);
bool ApplyHeaderRenderPlan(HWND hRichEdit, const HeaderRenderPlan& plan);

