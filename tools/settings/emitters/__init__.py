from emitters import cpp, markdown, native_themeability, typescript
from emitters.base import EmitError, Emitter

EMITTERS = {
    cpp.CppEmitter.name: cpp.CppEmitter,
    markdown.MarkdownEmitter.name: markdown.MarkdownEmitter,
    native_themeability.NativeThemeabilityEmitter.name:
        native_themeability.NativeThemeabilityEmitter,
    typescript.TypeScriptEmitter.name: typescript.TypeScriptEmitter,
}

__all__ = ["EMITTERS", "EmitError", "Emitter"]
