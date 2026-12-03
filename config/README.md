# Configuration

`settings.example` is the current native settings format. Copy manually to `~/.folio-settings` only if you want to replace existing settings. Fields: format version, dark flag, activity icon size, UI font size, editor font size, terminal font size, tab width, minimap flag, experimental advanced editor flag, right sidebar flag. Existing user settings are not automatically overwritten.

Theme example: `../themes/forest-night.ftheme`. Import via View > Color themes. Active theme stored in `~/.folio-theme.json`.

Language servers remain opt-in in the Language menu. SDL2 is the default CUI build backend; override using `-DCUI_PLATFORM=glfw` or `x11`.
