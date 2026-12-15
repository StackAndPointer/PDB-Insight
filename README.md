# PDB Insight

A powerful, lightweight PDB (Program Database) viewer tool based on Win32 API and DIA SDK.

---

## Screenshots

**Main Interface**

![Main Interface](screenshots/main_interface.png)

**Header View**

![Header View](screenshots/header_view.png)

---

## Features

### PDB Viewing

- **Tree View** - Browse all functions, classes, structs, unions, enums, and global variables
- **Details View** - View detailed properties (name, type, offset, size, etc.)
- **Header View** - Auto-generate C++ header declarations with syntax highlighting
- **Base Class Expansion** - Expand base class members to view complete structure

### Auto PDB Download

- Open DLL/EXE files directly, auto-download corresponding PDB from symbol server
- Custom mirror source support for faster downloads
- Auto-read PE debug info (GUID, Age)
- Drag & drop support for DLL/EXE files

### Export Functionality

- **CSV Format** - Export all data, functions only, or classes only
- **XML Format** - Structured export of all symbol information
- **JSON Layout** - Machine-readable reconstruction grades, issues, members, and offsets
- **IDL / Rust / C#** - Cross-language layout stubs for interop work
- **Direct C++ headers** - Export one type, separate files or a combined declaration header
- **Compilable C++ layouts** - Export a single C++17 `.h` with size and offset checks for the whole database
- **Enhanced Options** - Flatten namespaces, remove void params, include address comments

### Parsing and Comparison

- **Incremental disk cache** - Resume interrupted analysis and read type and function details on demand
- **ABI Diff** - Compare two PDBs and report type, member, offset, size, base, and vtable changes
- **Reconstruction Grades** - `exact`, `partial`, `layout-only`, and `unresolved`

See [docs/SUPPORT_MATRIX.md](docs/SUPPORT_MATRIX.md) for type coverage,
template behavior, and known limitations.

### Quality Gates

The repository ships a golden-sample suite that builds fixture PDBs, runs the
viewer against them, and compares layout, grades, offsets, base classes,
bitfields, vtable slots, ABI diff output, and every export format against
checked-in expectations. Type-recovery corrections can be supplied as
`--rename old=new` or through an override profile (`--overrides path`); the
File/Tools menus and the settings window expose the same overrides for
interactive use. `--declaration old=text` injects a full replacement
declaration for a type DIA could not reconstruct on its own.

The layout tests compile the generated header alongside the fixture definitions,
compare sizes and offsets, and check bitfield bytes at runtime. A real PDB was
also tested locally.

### C++ Header Modes

In **File**, choose direct export for source-like declarations, or compilable
export for one self-contained storage layout header. With PowerShell and MSVC:

```powershell
& '.\PDB Insight.exe' -q -e header --header-mode direct -c MyType -o MyType.h module.pdb
& '.\PDB Insight.exe' -q -e fullheader --header-mode compilable -o Layouts.h module.pdb
cl /nologo /std:c++17 /utf-8 /Zs /TP Layouts.h
```

Compilable mode requires an unfiltered `fullheader`. The `pdb_layout` namespace
contains storage types, not callable implementations. Unknown-size records
remain forward declarations. Compiling checks `sizeof` and addressable field
offsets; it does not prove calling conventions or virtual dispatch.

By default, analysis appends to `module.pdb.pdbcache.part` and publishes
`module.pdb.pdbcache` when complete. Reopen the same input to resume.
`--cache-status` reports reuse and resumed records. `--no-cache` holds the
parsed module in memory and can be much more expensive on large inputs.

### Search Function

- Case-insensitive symbol search with result counts
- Search history
- Search history dropdown menu

### Multi-language Support

- Chinese (Simplified) interface
- English interface
- Auto-detect system language
- Language files embedded in exe, no external dependencies

### Number Display Mode

- Hexadecimal display
- Decimal display
- Show both

### Command Line Support

```bash
PDBInsight.exe [options] [file]

Options:
  -h, --help        Show help
  -q, --quiet       Quiet mode (no UI, for batch processing)
      --cache PATH  Use a specific parser cache file
      --no-cache    Disable parser cache for this run
      --diff PDB    Compare another PDB and report ABI changes
      --diff-output PATH
                    Write ABI diff JSON to a specific file
      --template PATH
                    Template file for scripted export
  -d, --download    Auto-download PDB for DLL/EXE
  -e, --export      Export format (csv, classes-csv, xml, json, schema, enums, idl, rust, csharp, header, allheaders, fullheader, cheader, cheaders, fullcheader, template)
      --header-mode direct|compilable
  -o, --output      Output file/directory path
  -c, --class       Export specific class/struct
  -a, --all         Export all classes/structs
  -l, --list        List all classes in PDB

Examples:
  PDBInsight.exe mylib.pdb                  # Open PDB directly
  PDBInsight.exe -d kernel32.dll            # Open DLL and auto-download PDB
  PDBInsight.exe -e csv -o output.csv mylib.pdb  # Export to CSV
  PDBInsight.exe -e header -c MyClass -o MyClass.h mylib.pdb  # Export specific class
  PDBInsight.exe --diff old.pdb -o abi-diff.json new.pdb  # Detect ABI changes
  PDBInsight.exe -e template --template layout.tpl -o layout.txt mylib.pdb
  PDBInsight.exe -l mylib.pdb               # List all classes
```

### Complex C++ Policy

PDB files normally describe instantiated types, not the original template
declarations. PDB Insight therefore favors semantic fidelity and readable
concrete declarations over pretending to restore source text. Missing template
arguments, anonymous names, and external dependencies are marked explicitly.

### User Interface

- Resizable splitter
- Dedicated task progress and cancellation controls
- Keyboard shortcuts
- Right-click menu
- Drag & drop file opening (PDB, DLL, EXE)
- High DPI display support

---

## System Requirements

- Windows 7 or later

---

## Build Instructions

### Building with Visual Studio 2022

1. Open `PDBViewer.sln` solution file
2. Select configuration (Debug or Release) and platform (x64)
3. Click "Build" → "Build Solution" or press F7

### Building with Command Line

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" PDBViewer.sln /p:Configuration=Release /p:Platform=x64
```

Output: `x64\Release\PDB Insight.exe`

---

## Project Structure

```
PDBViewer/
├── src/
│   ├── Core/                    # Core window and application logic
│   │   ├── MainWindow.cpp/h     # Main window implementation
│   │   └── PDBViewer.cpp/h      # Application entry point
│   ├── Managers/                # Manager modules
│   │   ├── AppState.cpp/h       # Global state management
│   │   ├── ConfigManager.cpp/h  # Configuration management
│   │   ├── CommandLineManager.cpp/h # Command line management
│   │   ├── ControlsManager.cpp/h    # Controls management
│   │   ├── DragDropManager.cpp/h    # Drag-drop management
│   │   ├── ExportManager.cpp/h      # Export management
│   │   ├── HeaderViewManager.cpp/h  # Header view management
│   │   ├── LanguageManager.cpp/h    # Language management
│   │   ├── ListViewManager.cpp/h    # List view management
│   │   ├── PDBDownloader.cpp/h      # PDB download management
│   │   ├── SearchManager.cpp/h      # Search management
│   │   ├── SettingsManager.cpp/h    # Settings window
│   │   ├── TreeNodeHelper.cpp/h     # Tree node helper
│   │   └── TreeViewManager.cpp/h    # Tree view management
│   └── PDB/                     # PDB parsing and export
│       ├── PDBData.h            # Data structure definitions
│       ├── PDBParser.cpp/h      # PDB parser
│       ├── PDBExporter.cpp/h    # Export functionality
│       └── PDBHeaderGenerator.cpp/h # Header generator
├── i18n/                        # Internationalization
│   ├── zh-CN.json               # Chinese language file
│   └ en-US.json                 # English language file
├── docs/                        # Documentation
├── PDBViewer.sln                # Visual Studio solution
└── PDBViewer.rc                 # Resource file
```

---

## Usage

### Basic Operations

1. Launch `PDB Insight.exe`
2. Click "File" → "Open PDB File" or press Ctrl+O
3. Click "File" → "Open DLL/EXE File" to auto-download PDB
4. Browse and select items in the left tree view
5. View detailed properties in the "Details" tab
6. View auto-generated headers in the "Header View" tab
7. Use the search box to search symbols
8. Right-click for additional functions

### Keyboard Shortcuts

| Shortcut | Function |
|----------|----------|
| Ctrl+O | Open PDB file |
| Ctrl+C | Copy selected content |
| Ctrl+F | Search |
| Enter | Run the current search |
| Escape | Clear the search box |
| Tab / Shift+Tab | Move between controls |
| Arrow keys | Resize the focused splitter |

### Right-Click Menu

#### Tree View
- Toggle offset display format (hex/decimal/both)

#### Details Table
- Copy - Copy selected cell content
- Search - Search using selected content

#### Header View
- Copy - Copy selected text
- Search - Search using selected text

---

## Technology Stack

- **Language**: C++17
- **GUI Framework**: Win32 API
- **IDE**: Visual Studio 2022
- **Core Dependency**: DIA SDK (msdia140.dll)
- **Controls**: TreeView, ListView, TabCtrl, RichEdit
- **Encoding**: Unicode

---


## License

This project is licensed under the [MIT License](LICENSE).

## Author

StackAndPointer
