# PDB Insight Support Matrix

This document defines the intended fidelity of PDB Insight output. The goal is
semantic reconstruction, not source-level restoration.

## Reconstruction Grades

| Grade | Meaning |
| --- | --- |
| `exact` | Type size and member layout are complete, and emitted declarations should compile with minimal external dependencies. |
| `partial` | Member layout is complete, but template arguments, anonymous names, or external type spellings are incomplete. |
| `layout-only` | Size and offsets are trustworthy, but the declaration needs a caller-supplied dependency (external type/base) or carries reconstructed offsets, so it is not source-compatible on its own. |
| `unresolved` | The type identity itself is unknown (unresolved type, anonymous name, cyclic base), so even the reconstructed layout cannot be trusted. |

Every generated header starts with the grade and a list of known issues. JSON
exports expose the same information in each type's `grade` and `issues` fields,
plus structured `compileability` flags (`blocksCompile` and
`requiresExternalDeclarations`) so automation can distinguish a readable layout
from a declaration that should compile with local dependencies.
`requiresExternalDeclarations` is true specifically when an external type or
base spelling blocks compilation but could be unblocked by supplying a
declaration; unresolved type identity leaves it false even when `blocksCompile`
is true. The golden test
suite renders the fixture PDB and asserts grades, sizes, member offsets, base
offsets, bitfield positions, vtable slots, and structured compileability against
`tests/golden/expected/layout.json`. Graded headers that claim they are not
compile-blocked are also compiled with the local fixture headers as an
independent gate.

Grade precedence is conservative and, critically, distinguishes a *resolvable*
gap from an *unrepairable* one. A `layout-only` type has trustworthy
size/offsets but cannot compile standalone: an external type, external base, or
virtual base must be supplied, or an offset had to be reconstructed. Supplying
the missing declaration raises it toward `exact`/`partial`; it is never silently
claimed as `exact`. An `unresolved` type is different in kind: the type identity
itself is unknown, so no caller action can make the emitted layout trustworthy.
An unresolved identity therefore wins over template spelling, and a type is only
`partial` when its remaining gaps are limited to template spelling or anonymous
naming. `requiresExternalDeclarations` marks the `layout-only` dependency case so
automation can tell the two apart without parsing issue codes.

## Type Coverage

| Type or feature | Reconstruction | Notes |
| --- | --- | --- |
| C structs and unions | `exact` or `partial` | Layout is reconstructed from DIA symbols. Anonymous aggregates can be expanded when enabled. |
| C++ classes | `exact`, `partial`, or `layout-only` | Multiple inheritance, virtual bases, access control, and vtable slots are represented when DIA exposes them. Nested UDTs exposed under a class are emitted inline before members that reference them, so `Outer::Inner` declarations can compile. |
| Multiple inheritance | `partial` | Base offsets are emitted. Some base-class members can require expansion to preserve the full layout. |
| Virtual inheritance | `layout-only` | Direct base offsets are reconstructed. DIA does not expose the virtual-base subobject offset: `get_offset` returns `E_DIA_VALUE_INVALID`, and `get_virtualBasePointerOffset`/`get_virtualBaseDispIndex` carry the vbptr slot, not the resolved displacement. The shared virtual base is therefore declared but not expanded into members, and the output records a `virtual_base` issue instead of fabricating an offset. |
| Bitfields | `exact` or `partial` | Bit position and width are preserved when available. Bitfield names are sometimes synthetic. |
| Anonymous unions and structs | `exact` or `partial` | Optional expansion preserves member visibility when DIA exposes an anonymous UDT wrapper. Some toolchains flatten anonymous members into the enclosing record before the PDB is written; PDB Insight detects repeated-offset groups, preserves the real shared offsets, and regroups them as a `union` instead of reconstructing sequential offsets. Anonymous struct groups are emitted as inline fields because DIA does not retain the source-level wrapper name. |
| Enums | `exact` or `partial` | Underlying type and values are emitted. Scoped and anonymous names can differ from source. |
| Instantiated templates | `partial` | Concrete instantiations keep the readable specialization name, such as `GoldenTemplate<int>`, and are graded partial because original template parameter names are generally unavailable. |
| Uninstantiated templates | `unresolved` | PDBs usually do not contain enough source information to reconstruct these. If DIA gives no usable type spelling, the declaration carries a placeholder instead of a guessed name. The placeholder text is configurable (`exportTemplatePlaceholder` in `config.ini`, or CLI `--template-placeholder`); the default is `/* template-param */`. |
| External or forward-declared types | `layout-only` | Output needs a user-provided declaration or include file; the offsets are otherwise trustworthy. |
| Unknown type identity (DIA gave no usable spelling) | `unresolved` | No caller action can repair the missing identity; the declaration carries a `/* template-param */` placeholder and reports `unresolved_type`. |
| Function pointer and complex declarators | `partial` | Structured type references preserve arrays, pointers, references, and calling conventions; spelling can still require review. |

## Calling Conventions

The parser records `cdecl`, `stdcall`, `fastcall`, `vectorcall`, `thiscall`,
and unknown calling conventions when DIA exposes them. Generated headers and
syntax highlighting preserve these where they affect the declaration.

## Compiler and PDB Scope

PDB Insight is designed for Microsoft DIA Symbol PDBs, especially PDBs produced
by Visual C++ toolchains. Other producers may expose less type information.

## Type-Recovery Overrides

The shared export pipeline resolves type spellings through a user override
profile before rendering. Pass `--rename old=new` (repeatable) for ad-hoc
corrections, or `--overrides <path>` for a profile with one `Original=Renamed`
entry per line. Overrides apply to declaration names, member type spellings,
and base-class lists, so corrected names show up consistently in headers,
JSON, CSV, XML, IDL, Rust, C#, and template output.

Override profiles only replace spellings; they do not fabricate layout data.
When a type's structure is unknown, the reconstruction grade and issue list
still report that gap.

The type-recovery dialog can also persist a full replacement declaration.
`--declaration Original=text` applies the same field from the command line.
When a replacement declaration is present it is emitted by the shared header
pipeline instead of the reconstructed body, so the recovered text is what GUI
and CLI exports actually consume.
The parser does not promise:

- original template parameter names
- original anonymous aggregate names
- exact source formatting or comments
- complete reconstruction of uninstantiated templates
- stable ABI when a generated type depends on an external unresolved type

## Cache and Identity

Normal loads append checksummed function and type records in batches to
`<input>.pdbcache.part`. An interrupted run reuses the verified prefix for the
same GUID, age, input path and nested-type setting. Globals and enums are
collected again. Only a completed journal replaces `<input>.pdbcache`.
If another process owns the writer lock or the directory isn't writable, a
private temporary disk cache keeps the current load usable but cannot resume
on the next run. `--no-cache` opts into in-memory parsing.

## Lazy Type Inventory

The GUI keeps the previous module until the background load succeeds. With
caching on, the new module holds searchable summaries, globals and enums.
Member trees and function parameters are read by record offset when needed.
No live DIA session is required after loading.

The CLI exposes a names-only inventory through `--lazy-types -l` for diagnostics
and batch probing. When `--type` is supplied, the CLI materializes only the
selected UDTs (plus nested/base dependencies by default) from that inventory
session instead of walking every record in the module.

## Export Formats

Direct renderers use `TypeLayoutModel`. The compilable writer uses the original
record extents and offsets to represent overlapping storage and base subobjects.

| Format | Layout fidelity | Notes |
| --- | --- | --- |
| Direct C++ header | Source-like declarations | Includes available bases, nested types, anonymous aggregates, bitfields and reconstruction notes. External declarations may be needed. |
| Compilable C++ header | MSVC C++17 storage layouts | `-e fullheader --header-mode compilable` only. One file with `sizeof` and `offsetof` assertions. Unnamed struct overlays use the MSVC extension. |
| JSON | Full model, canonical | Schema `pdb-insight.layout/4`. Carries `memberKind` (`field`, `base`, `anonymous-aggregate`, `bitfield`, `union-group-member`, `static`) plus offset, size, access, base/anonymous/static flags, union group, bit positions, template instance, nested types, display sections, issues, and compileability flags. |
| CSV (classes) | Full model rows | One row per emitted member with the canonical `Member Kind`; expanded base members carry a `Base::member` name and `Is Base Class`. Includes grade, issues, size, offset, bit position, union group, and union-member flag. |
| XML | Full model | Per-type grade, base classes with resolved offsets, member `memberKind`, offsets/sizes, bit positions, union group, and issue codes. |
| IDL | Layout-complete, layout-only semantics | Plain fields with `// offset N` comments. Preserves padded multiple-inheritance offsets. Not a COM/interface description. |
| Rust | Layout-complete | `#[repr(C)]` structs; explicit field offsets preserved; flattened anonymous unions flagged because `repr(C)` cannot express overlap. |
| C# | Layout-complete | `[StructLayout(LayoutKind.Explicit)]` with `[FieldOffset]` per member, so overlapping anonymous-union members and padded bases are preserved exactly. |
| Template / scripted | Model variables | `{{type.template.*}}` exposes recovered template instance base name and arguments; issue and type filters select records. |
| ABI diff JSON | Model diff | Added/removed types and members, offset/size/type changes, base changes, vtable index changes, and flattened anonymous-union overlap changes (`member-overlap-changed`), with a `breaking` flag. |

| Format | Intended use |
| --- | --- |
| C++ header | Human-readable reconstruction and SDK bootstrapping. |
| JSON | Automation, regression checks, and custom tooling. Uses schema `pdb-insight.layout/4`, emits both an ordered `types` array and a strict `typesByName` dictionary, includes a `schemaFields` descriptor for member/base/template/vtable/nested metadata, exposes `templateInstance` for instantiated template UDTs, exposes `displaySections` (the canonical `base-classes` / `nested-types` / `virtual-functions` / `members` section list consumed by renderers), and includes `compileability` so callers can tell whether a declaration is blocked by unresolved or external type information. Nested-type entries carry their own recursive `nestedTypes` array so deep `Outer::Inner::Payload` graphs remain inspectable without flattening. |
| Template / scripted | Sandboxed text templates with type filters, base/vtable/issue/nested-type expansion, canonical `displaySections`, a `{{nameStyle}}flat` naming rule, and issue filters. This is the current plugin surface; there is no binary plugin loader. |
| CSV / XML | Spreadsheet and symbol inventory workflows. CSV emits `Member Kind`, `Union Group`, and XML emits `memberKind`/`unionGroup`; both retain `isUnionMember` for flattened anonymous-union rows. |
| IDL | COM-oriented interop stubs. Header and grade comments use the active language resources. |
| Rust | `#[repr(C)]` layout inspection. Header and anonymous-union overlap comments use the active language resources. |
| C# | `[StructLayout]` layout inspection. Header and anonymous-union overlap comments use the active language resources. |
| ABI diff JSON | Detecting added, removed, shifted, or changed members and virtual functions. |

## Targeted Export

Large PDBs can be exported without materializing layouts for every record by
passing `--type <name>` (repeatable) to the CLI. Matching types are kept, nested
types are retained because the enclosing declaration cannot compile without
them, and base classes are retained by default so the selected declaration stays
compilable. Pass `--no-base-types` to keep only the selected records.

Filtering happens before layout and text generation, and the targeted path
resolves only the selected inventory symbols through DIA. The full-module parse
cache is intentionally not reused or written for a partial export, so a later
bulk export cannot silently receive an incomplete module. Together these bound
the cost of `classes-csv`, `json`, `xml`, header, and cross-language exports on
multi-hundred-megabyte PDBs.
## Export Surfaces

The same `PDBExporter` and `TemplateExporter` entry points back both command
line and GUI exports. The File menu exposes CSV, classes CSV, functions CSV,
XML, JSON, ABI diff JSON, IDL, Rust, C#, template, current-class header, all
headers, and Enums.h, so a reconstruction feature added to the shared exporter
is reachable from either surface. CLI formats remain the automation contract and
the golden suite exercises them directly.

JSON layout output, ABI diff JSON output, and the cross-language exports are all
covered by the golden suite against the fixture PDBs. The ABI diff gate asserts
type additions, member additions and removals, base-offset movement, member type
changes, vtable slot additions, and vtable slot index movement, and verifies the
`breaking` flag for each class of change.

## Storage Layout Limits

The compilable writer emits dependencies first and prefers natural alignment.
It uses packing when measured offsets require it, byte ranges for unexplained
storage and fixed-width values for foreign-width pointers. Unknown-size types
are forward-declared. Bases with known offsets become fields; virtual bases,
methods and dispatch are not reconstructed as a callable ABI. Inferred offsets
are not independent evidence. Bitfields have no C++ `offsetof`; the regression
fixture checks their bytes against the original definitions.

## ABI Diff Semantics

ABI diff reports type additions and removals, size changes, base changes,
member additions and removals, offset/size/type changes, virtual-function
additions, removals, and index changes, and flattened anonymous-union alias
changes. Membership is taken from the shared `TypeLayoutModel`, not the raw
`ClassInfo` list, so DIA-flattened anonymous-union members and base-expanded
members participate in the diff instead of being silently ignored.

Breaking changes are marked conservatively. Removing a type or member, changing
an offset, size, or type, changing a base class, changing a vtable slot, and
changing an anonymous-union overlap group are treated as breaking. Adding a type is non-breaking.

Unnamed members are not matched by name during diffing; they are omitted from
member comparisons rather than compared against unrelated anonymous members.
This avoids false reports with empty member details.

## Known Limitations

- DIA can omit source names for template parameters and anonymous types. The
  placeholder used in their place is configurable via `exportTemplatePlaceholder`
  / `--template-placeholder`.
- A type may be readable and layout-correct while still not compiling without
  external declarations.
- Member offsets can require reconstruction when a PDB omits explicit offsets.
  Reconstructed offsets are marked in the layout model.
- Record alignment is not exposed by DIA and is inferred from member and base
  alignment. Headers mark it with an `alignment_inferred` note rather than
  claiming a known value.
- Header text is a rendering of the layout model. The structured JSON export is
  the canonical machine-readable representation.
- The UI uses a shared parse and export pipeline. Class, struct, union, enum,
  function, and global-variable header views render through
  `PDBHeaderGenerator::Generate*HeaderViewDocument`, which report the token range
  of every name, keyword, comment, and literal they emit (banner, declaration
  body, virtual-function table, and additional-information block). Those views
  are coloured from parsed model data rather than by re-lexing the rendered text.
