# Syntax languages

Folio ships a native, data-driven syntax highlighter with definitions for
more than 130 built-in languages and file formats, including C/C++, Python,
JavaScript/TypeScript, Rust, Go, Java, C#, Kotlin, Swift, Dart, PHP, Ruby,
Lua, SQL, HTML, CSS/SCSS, JSON, YAML, TOML, Markdown, shell variants,
Dockerfile, Makefile, CMake, Terraform, GraphQL, Protobuf, shaders,
hardware languages, Lisp-family languages, and many configuration formats.

Detection uses, in order:

1. a shebang line;
2. custom-language filenames and extensions;
3. built-in filenames such as `Dockerfile`, `Makefile`, and
   `CMakeLists.txt`;
4. the longest matching extension, including compound extensions;
5. a small number of content signatures;
6. the **Generic** definition for unknown code-like files.

Plain text remains available explicitly from **Language > Syntax language**.
The language picker is searchable by display name or language ID.

Languages that the classic CUI editor cannot tokenize are automatically
shown with Folio's own tokenizer/editor surface so they are highlighted
instead of falling back to plain text. Turning on **Settings > Editor >
Advanced editor** uses that surface for every language.

## Add a custom language

Use **Language > Import custom language** to install a JSON definition, or
**Language > Create custom language** to create and open a starter file.
Definitions are stored in:

```text
$XDG_CONFIG_HOME/folio/languages/*.json
```

or, when `XDG_CONFIG_HOME` is unset:

```text
~/.config/folio/languages/*.json
```

Set `FOLIO_LANGUAGES_DIR` to use another directory. After editing a
definition, save it and choose **Language > Reload custom languages**.
Custom definitions override built-in filename/extension detection.

Example:

```json
{
  "name": "NovaLang",
  "id": "novalang",
  "extensions": ["nova"],
  "filenames": ["Novafile"],
  "keywords": ["orbit", "launch", "return"],
  "types": ["Rocket", "Int", "String"],
  "constants": ["true", "false", "null"],
  "lineComments": ["//"],
  "blockComments": [["/*", "*/"]],
  "strings": [["\"", "\""], ["'", "'"], ["`", "`"]],
  "annotations": true,
  "variables": true
}
```

### Fields

| Field | Meaning |
|---|---|
| `name` | Display name in the language picker and status bar. Required. |
| `id` | Stable language ID. Required; starts with a letter/digit and may contain letters, digits, `-`, `_`, `+`, `#`, and `.`. |
| `extensions` | File extensions, with or without a leading dot. Compound extensions such as `blade.php` are supported. |
| `filenames` | Exact basenames such as `Dockerfile` or `Novafile`. |
| `keywords` | Words highlighted as keywords. |
| `types` | Words highlighted as types. |
| `constants` | Words highlighted as constants. |
| `lineComments` | Up to three line-comment prefixes. |
| `blockComments` | Up to four `[start, end]` pairs. |
| `strings` | Up to six `[start, end]` pairs. Multiline delimiters carry state across lines. |
| `classicLanguage` | Optional CUI classic-editor mapping: `c`, `cpp`, `js`, `ts`, `python`, `rust`, `go`, `json`, `shell`, `sql`, or `text`. Omit it to always use Folio's tokenizer. |

At least one extension or filename is required. Optional boolean flags are
`caseInsensitive`, `preprocessor`, `markup`, `keyValue`, `json`, `css`,
`markdown`, `diff`, `charLiteral`, `variables`, `annotations`,
`hyphenIdentifiers`, `primeIdentifiers`, `noEscape`, and
`lineCommentAtStart`.

Definitions are validated before import. Invalid files in the languages
directory are skipped and reported; they do not prevent Folio from starting
or other custom languages from loading. A definition file may be at most
256 KiB, and Folio loads at most 64 custom languages.

See `config/custom-language.example.json` for a copyable starter definition.
