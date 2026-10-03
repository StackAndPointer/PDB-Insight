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
| `{{types}}` | Expanded output for every class, struct, and union. |

Inside `{{types}}`, each type repeats the template between the `{{types}}`
marker. The following variables are available:

| Variable | Meaning |
| --- | --- |
| `{{type.name}}` | Type name. |
| `{{type.kind}}` | `class`, `struct`, or `union`. |
| `{{type.grade}}` | Reconstruction grade. |
| `{{type.size}}` | Type size in bytes. |
| `{{type.memberCount}}` | Number of members in the layout model. |
| `{{type.members}}` | Expanded member lines. |

Example template:

```text
// module {{module.name}}
// pdb {{module.pdb}}
{{types}}
type {{type.kind}} {{type.name}} grade={{type.grade}} size={{type.size}} members={{type.memberCount}}
{{type.members}}
end
```

## Scope

Template export is intended for custom SDK inventory files, build-system
metadata, documentation and audit output, and project-specific naming rules.

It is deliberately sandboxed text expansion, not a general scripting engine.
If executable plug-ins are needed later, they should use a separate stable ABI
instead of embedding host-language execution in the viewer.
