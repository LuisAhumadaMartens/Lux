**Els noms del producte i dels paquets poden canviar abans de la versió 1.0.0.** Fins aleshores, Lux no es publicarà a npm. Als exemples, `lux` és un nom del mapa d’importacions. Consulta l’[ADR-0041](../adr/0041-releases-and-package-publication.md).

Aquesta guia t’explica com passar d’una còpia local del repositori a una pàgina que reprodueix un vídeo amb l’element `<lux-player>`.

## Compila el motor i prepara l’SDK

Instal·la els [requisits de compilació](https://github.com/LuisAhumadaMartens/Lux/blob/main/CONTRIBUTING.md) i la versió de l’SDK d’Emscripten que indica el repositori. Aquestes ordres compilen el motor d’un sol fil en mode de producció i apleguen els fitxers necessaris en una carpeta.

{{sh}}

L’exemple fa servir aquesta estructura.

| Camí | Contingut |
|---|---|
| `engine/lux_web_bindings.mjs`, `engine/lux_web_bindings.wasm` | Motor de reproducció |
| `lux/` | Mòduls de l’SDK de la carpeta `web/` i icones |
| `design-tokens.css` | Variables de disseny del reproductor |

L’script també copia els fitxers de la demo. Si només vols publicar la teva pàgina, pots suprimir `index.html`, `main.mjs`, `demo.mjs`, `engine.mjs`, `state.mjs`, `presets.mjs`, `presets.json` i `demo.css`.

## Crea la pàgina

El mapa d’importacions associa els noms de l’SDK als fitxers de `lux/`. La pàgina carrega els estils i declara el reproductor.

{{html}}

El mapa només inclou els mòduls que importa l’exemple. Si en necessites un altre, consulta la llista de la [demo web](../apps/web-demo.md) i afegeix-lo al mapa.

## Connecta el reproductor

L’script carrega el motor, crea una instància de `LuxPlayer` i la connecta a l’element. Fes servir el `videoElement` del mateix element perquè el vídeo es mostri sota els controls.

{{js}}

Serveix la carpeta amb un servidor HTTP i obre `embed.html?src=<URL>`. Pots fer servir una llista HLS, un manifest DASH o un fitxer multimèdia. El servidor del vídeo ha de permetre peticions d’altres orígens. Una pàgina HTTPS no pot carregar contingut HTTP.

1. `playableAddress` comprova l’adreça rebuda a `src`. Accepta HTTPS i, només per a adreces locals, HTTP. Així s’evita que un enllaç triï un protocol arbitrari.
2. `defineLuxPlayer()` registra `<lux-player>`. El pots cridar diverses vegades. La importació del mòdul no l’executa.
3. `loadWasm` tria la variant del motor. Amb `threading: "single"` no calen capçaleres de resposta especials. La versió de diversos fils requereix aïllament entre orígens. Consulta l’[ADR-0037](../adr/0037-wasm-threading-and-cross-origin-isolation.md).
4. `LuxPlayer.create` crea el reproductor amb el mòdul del motor.
5. `attachPlayer` connecta el reproductor a l’element, que crea els controls i escolta els esdeveniments. En assignar `src` comença la càrrega. L’element no crea ni destrueix el reproductor.

## Altres recursos

- [Atributs, esdeveniments i parts de `<lux-player>`](../architecture/web-player-element.md)
- [Selecció de la sortida amb MSE i WebCodecs](../architecture/web-output-selection.md)
- [Referència de configuració](../reference/settings/README.md) i [tauler de la demo](../apps/web-demo.md)
- [Tipus de l’SDK](../architecture/web-typed-sdk.md)

## Com es verifica aquesta guia

Els exemples provenen dels fitxers del repositori. `tools/ci/check_guide_samples.py` comprova que coincideixin amb els blocs originals. `tools/site/scripts/web-guide.test.mjs` executa l’script amb el carregador real i dobles de prova per als altres mòduls. També comprova els camins del mapa d’importacions. El flux de Pages executa aquestes proves. La integració contínua encara no prova aquesta guia en un navegador amb el motor compilat.
