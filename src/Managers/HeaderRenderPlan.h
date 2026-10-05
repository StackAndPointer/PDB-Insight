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

// Record where a token was appended while a header string is being built. The
// caller captures the output length before and after appending, then reports
// that range with the kind the parsed record already knows. This is what lets
// the header view colour tokens from the model instead of re-lexing the
// rendered text.
class SyntaxSpanRecorder {
public:
    void AddComment(size_t begin, size_t end) { Add(begin, end, SyntaxKind::Comment); }
    void AddType(size_t begin, size_t end) { Add(begin, end, SyntaxKind::Type); }
    void AddFunction(size_t begin, size_t end) { Add(begin, end, SyntaxKind::Function); }
    void AddKeyword(size_t begin, size_t end) { Add(begin, end, SyntaxKind::Keyword); }
    void AddQualified(size_t begin, size_t end) { Add(begin, end, SyntaxKind::QualifiedIdentifier); }
    void AddLiteral(size_t begin, size_t end) { Add(begin, end, SyntaxKind::Literal); }

    const std::vector<SyntaxSpan>& Spans() const { return m_spans; }
    bool Empty() const { return m_spans.empty(); }
    std::vector<SyntaxSpan> Take() { return std::move(m_spans); }

private:
    void Add(size_t begin, size_t end, SyntaxKind kind) {
        if (begin >= end) return;
        m_spans.push_back({ begin, end, kind });
    }
    std::vector<SyntaxSpan> m_spans;
};

// Build spans from the parsed record that produced the header, so ranges come
// from model-known token kinds. Falls back to the text lexer when no model is
// supplied.
std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const ClassInfo& type,
    const ModuleInfo* module);
std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const EnumInfo& type);
std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const FunctionInfo& func);
std::vector<SyntaxSpan> BuildModelSyntaxSpans(
    const std::wstring& sourceText, const GlobalVariableInfo& var);

bool ApplyHeaderRenderPlan(HWND hRichEdit, const HeaderRenderPlan& plan);
size_t MapRichEditModelOffset(const std::wstring& modelText,
                              size_t modelOffset);
// Build a render plan from model-derived spans when the record is available.
HeaderRenderPlan BuildHeaderRenderPlanFromModel(
    const std::wstring& sourceText, const ClassInfo& type,
    const ModuleInfo* module);

