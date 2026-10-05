# Template Export

Template export is a lightweight scripted export path for build systems and
custom tooling. It does not load native plug-ins or execute arbitrary code.
Instead, it expands a text template against the parsed module and structured
layout model.

## Usage

```powershell
PDB Insight.exe -q -e template --template layout.tpl -o layout.txt module.pdb
```

The `scripted` export format is an alias for `template`.

## Variables

| Variable | Meaning |
| --- | --- |
| `{{module.name}}` | DIA module name. |
| `{{module.pdb}}` | PDB file path used for the export. |
| `{{module.typeCount}}` | Total number of class, struct, and union records. |
| `{{module.selectedTypeCount}}` | Number of records remaining after filters. |
| `{{types}}` | Expanded output for every class, struct, and union. |

Inside `{{types}}`, each type repeats the template between the `{{types}}`
marker. The following variables are available:

| Variable | Meaning |
| --- | --- |
| `{{type.name}}` | Type name. |
| `{{type.kind}}` | `class`, `struct`, or `union`. |
| `{{type.grade}}` | Reconstruction grade. |
| `{{type.size}}` | Type size in bytes. |
| `{{type.alignment}}` | Inferred type alignment in bytes. |
| `{{type.memberCount}}` | Number of members in the layout model. |
| `{{type.index}}` | Zero-based index in the filtered output. |
| `{{type.baseCount}}` | Number of direct base classes. |
| `{{type.vtableCount}}` | Number of virtual functions. |
| `{{type.members}}` | Expanded member lines. |
| `{{type.bases}}` | Expanded base-class lines. |
| `{{type.vtable}}` | Expanded virtual-function lines. |
| {{type.issues}} | Reconstruction issues as code: detail lines. |
| {{type.template.isInstance}} | 	rue when the record is an instantiated template. |
| {{type.template.baseName}} | Template base name, such as GoldenTemplate. |
| {{type.template.argumentCount}} | Number of recovered template arguments. |
| {{type.template.arguments}} | Recovered template arguments, one per line. |

Example template:

```text
// module {{module.name}}
// pdb {{module.pdb}}
{{types}}
type {{type.kind}} {{type.name}} grade={{type.grade}} size={{type.size}} members={{type.memberCount}}
{{type.members}}
end
```

## Filters and ordering

Filter directives are ordinary single-line directives inside the per-type block:

```text
{{typeFilter}}Golden*
{{issueFilter}}external_type
{{sortByName}}true
```

`typeFilter` supports `*` and `?` wildcards. `issueFilter` keeps only types that
carry the named reconstruction issue, such as `template_instance`,
`external_type`, or `offset_unknown`. When a template contains no `{{types}}`
marker, the whole template is treated as the per-type block, which is convenient
for filtered inventory output.

## Unresolved Placeholders

Where a template parameter or type identity cannot be recovered, the renderer
emits a placeholder. The default is `/* template-param */`. Override it per run
with `--template-placeholder <text>`, or persistently with
`exportTemplatePlaceholder=<text>` in `config.ini`. The same spelling is used in
the header body and in the reconstruction-grade banner, so the two cannot drift
apart.

## Scope

Template export is intended for custom SDK inventory files, build-system
metadata, documentation and audit output, and project-specific naming rules.

It is deliberately sandboxed text expansion, not a general scripting engine.
If executable plug-ins are needed later, they should use a separate stable ABI
instead of embedding host-language execution in the viewer.
