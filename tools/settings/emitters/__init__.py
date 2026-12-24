from emitters import (
    cpp,
    kotlin_settings,
    markdown,
    native_themeability,
    swift_settings,
    typescript,
)
from emitters.base import EmitError, Emitter

EMITTERS = {
    cpp.CppEmitter.name: cpp.CppEmitter,
    kotlin_settings.KotlinSettingsEmitter.name:
        kotlin_settings.KotlinSettingsEmitter,
    markdown.MarkdownEmitter.name: markdown.MarkdownEmitter,
    native_themeability.NativeThemeabilityEmitter.name:
        native_themeability.NativeThemeabilityEmitter,
    swift_settings.SwiftSettingsEmitter.name:
        swift_settings.SwiftSettingsEmitter,
    typescript.TypeScriptEmitter.name: typescript.TypeScriptEmitter,
}

__all__ = ["EMITTERS", "EmitError", "Emitter"]
