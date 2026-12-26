**Los nombres del producto y de los paquetes pueden cambiar antes de la versión 1.0.0.** Hasta entonces, Lux no se publicará en npm. En los ejemplos, `lux` es un nombre del mapa de importaciones. Consulta [ADR-0041](../adr/0041-releases-and-package-publication.md).

Esta guía te muestra cómo pasar de una copia local del repositorio a una página que reproduce un video con el elemento `<lux-player>`.

## Compila el motor y prepara el SDK

Instala los [requisitos de compilación](https://github.com/LuisAhumadaMartens/Lux/blob/main/CONTRIBUTING.md) y la versión del SDK de Emscripten que indica el repositorio. Estos comandos compilan el motor de un solo hilo en modo de producción y reúnen los archivos necesarios en una carpeta.

{{sh}}

El ejemplo usa esta estructura.

| Ruta | Contenido |
|---|---|
| `engine/lux_web_bindings.mjs`, `engine/lux_web_bindings.wasm` | Motor de reproducción |
| `lux/` | Módulos del SDK de la carpeta `web/` e íconos |
| `design-tokens.css` | Variables de diseño del reproductor |

El script también copia los archivos de la demo. Si solo quieres publicar tu página, puedes eliminar `index.html`, `main.mjs`, `demo.mjs`, `engine.mjs`, `state.mjs`, `presets.mjs`, `presets.json` y `demo.css`.

## Crea la página

El mapa de importaciones asocia los nombres del SDK con los archivos de `lux/`. La página carga los estilos y declara el reproductor.

{{html}}

El mapa solo incluye los módulos que importa el ejemplo. Si necesitas otro, consulta la lista de la [demo web](../apps/web-demo.md) y agrégalo al mapa.

## Conecta el reproductor

El script carga el motor, crea una instancia de `LuxPlayer` y la conecta al elemento. Usa el `videoElement` del propio elemento para que el video se muestre debajo de sus controles.

{{js}}

Sirve la carpeta con un servidor HTTP y abre `embed.html?src=<URL>`. Puedes usar una lista HLS, un manifiesto DASH o un archivo multimedia. El servidor del video debe permitir solicitudes de otros orígenes. Una página HTTPS no puede cargar contenido HTTP.

1. `playableAddress` verifica la dirección recibida en `src`. Acepta HTTPS y, solo para direcciones locales, HTTP. Así se evita que un enlace elija un protocolo arbitrario.
2. `defineLuxPlayer()` registra `<lux-player>`. Puedes llamarlo varias veces. Importar el módulo no lo ejecuta.
3. `loadWasm` elige la variante del motor. Con `threading: "single"` no necesitas encabezados de respuesta especiales. La versión de varios hilos requiere aislamiento entre orígenes. Consulta [ADR-0037](../adr/0037-wasm-threading-and-cross-origin-isolation.md).
4. `LuxPlayer.create` crea el reproductor con el módulo del motor.
5. `attachPlayer` conecta el reproductor al elemento, que crea los controles y escucha los eventos. Al asignar `src` comienza la carga. El elemento no crea ni destruye el reproductor.

## Otros recursos

- [Atributos, eventos y partes de `<lux-player>`](../architecture/web-player-element.md)
- [Selección de salida con MSE y WebCodecs](../architecture/web-output-selection.md)
- [Referencia de configuración](../reference/settings/README.md) y [panel de la demo](../apps/web-demo.md)
- [Tipos del SDK](../architecture/web-typed-sdk.md)

## Cómo se verifica esta guía

Los ejemplos provienen de los archivos del repositorio. `tools/ci/check_guide_samples.py` comprueba que coincidan con los bloques originales. `tools/site/scripts/web-guide.test.mjs` ejecuta el script con el cargador real y dobles de prueba para los otros módulos. También verifica las rutas del mapa de importaciones. El flujo de Pages ejecuta estas pruebas. La integración continua aún no prueba esta guía en un navegador con el motor compilado.
