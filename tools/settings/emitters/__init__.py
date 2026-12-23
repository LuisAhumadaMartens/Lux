from emitters import cpp, markdown, native_themeability, swift_settings, typescript
from emitters.base import EmitError, Emitter

EMITTERS = {
    cpp.CppEmitter.name: cpp.CppEmitter,
    markdown.MarkdownEmitter.name: markdown.MarkdownEmitter,
    native_themeability.NativeThemeabilityEmitter.name:
        native_themeability.NativeThemeabilityEmitter,
    swift_settings.SwiftSettingsEmitter.name:
        swift_settings.SwiftSettingsEmitter,
    typescript.TypeScriptEmitter.name: typescript.TypeScriptEmitter,
}

__all__ = ["EMITTERS", "EmitError", "Emitter"]
