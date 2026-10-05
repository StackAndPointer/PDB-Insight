#pragma once

#include "PDBData.h"
#include <string>
#include <vector>

namespace Syntax {

// Lexical analysis is independent of Win32 controls and PDB rendering. The
// semantic layer only adds ranges for names the parser already knows; it does
// not re-parse or re-find text.
std::vector<SyntaxSpan> Lex(const std::wstring& sourceText);
std::vector<SyntaxSpan> Analyze(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames);

}  // namespace Syntax
