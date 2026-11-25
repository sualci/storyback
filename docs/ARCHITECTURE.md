# StoryBack: arquitectura y flujo

StoryBack es una app nativa (C99) para PocketBook que resume lo que ya has leído de un EPUB a medias, sin
spoilers. Este documento explica cómo está montado el repositorio, el flujo de principio a fin y por qué se
tomaron las decisiones técnicas. Para instalar y configurar, ver el [README](../README.md); para compilar, [BUILD.md](BUILD.md).

## 1. Flujo de extremo a extremo

```
 explorer-3.db            EPUB                          servicio de IA
 (firmware)                                             (Gemini / OpenAI-compatible)
      │                     │                                  ▲        │
 1. libros a medias         │                                  │        │
      ▼                     │                                  │        │
 2. libro elegido ──► 3. CFI ─► texto anterior ─► 4. cola ─► 5. petición ─► 6. JSON ─► 7. resumen guardado
    + posición (CFI)       (verificado)          (max_chars)    HTTPS         (esquema)     y paginado
```

### 1. Detectar los libros a medias (`src/position/pbr_position_db.c`)

El firmware guarda el estado de lectura en `/mnt/ext1/system/explorer-3/explorer-3.db` (SQLite). La tabla
`books_settings` tiene, por libro, `opentime`, `cpage/npage`, `completed` y `position`. En los EPUB,
`position` es un **EPUB CFI** con la forma `pbr:/webkit?##epubcfi(/6/14!/4/2/36/1:0)`: un puntero preciso al
elemento y al carácter donde se quedó el lector, independiente del tamaño de fuente.

`pbr_position_recent()` recorre `books_settings` por `opentime` descendente y se queda, por libro, con la fila
más reciente. Descarta:

- libros terminados (`completed`),
- posiciones que no empiezan por `pbr:/webkit?##epubcfi(` (PDF, cómics, otros formatos),
- libros cuyo `.epub` no existe en disco (se resuelve con `files` ⋈ `folders`),
- libros con menos de un 1 % leído (el % sale de `cpage/npage` y es **solo para mostrar**).

El resultado alimenta la pantalla "En curso": portada, título, autor y barra de progreso. Las portadas las
saca el propio firmware con `GetBookCover()` de InkView, así que no hay extractor propio.

**La base de datos del firmware nunca la abre SQLite.** Se copian sus bytes (y los del `-wal`) con E/S de
fichero normal a un directorio temporal privado, y las consultas van sobre esa copia con
`PRAGMA query_only=ON` y `quick_check`. Así StoryBack no puede escribir, bloquear ni provocar un checkpoint
en la BD del lector. Si la copia sale incoherente (el lector escribía en ese momento) se reintenta hasta 3
veces.

### 2. Elegir libro y verificar la posición (`src/app/pbr_recap_session.c`)

Al tocar un libro se abre su ficha. "Crear resumen" llama a `pbr_recap_session_refresh_book()`, que une la
posición con el analizador EPUB. El contrato es estricto: **solo si el CFI se lee, se resuelve y se verifica
contra el EPUB se obtiene texto**. Cualquier duda devuelve error y ningún texto. Nunca se infiere una posición
a partir de páginas ni de porcentajes.

Hay una caché de la última extracción correcta (`extract.cache`), válida mientras coincidan libro, tamaño y
mtime del EPUB y CFI. Guarda metadatos y los últimos 700 bytes, nunca el texto completo.

### 3. Coger el fragmento leído (`src/epub/`)

El analizador abre el EPUB, resuelve el CFI y extrae **solo el texto anterior a la posición**:

1. `META-INF/container.xml` → fichero OPF.
2. OPF → `manifest` y `spine` (orden real de lectura).
3. El CFI se resuelve a (documento del spine, elemento, offset de texto). Los pasos de paquete son `/6/N`;
   en el XHTML los pasos pares son elementos hijo y los impares, texto tras el elemento anterior. Las
   aserciones `[id]` se comprueban y los offsets se cuentan en unidades UTF-16, como pide la especificación.
4. Se concatena el texto de todos los capítulos lineales anteriores completos más el del capítulo actual hasta
   el offset. Se ignoran `head`, `script` y `style`, se insertan saltos de línea por bloques y se colapsan los
   espacios. Una palabra cortada por el offset se descarta (`trim_partial_word`).

Si el documento, el elemento o el offset no existen, hay DRM, el XHTML está mal formado o el CFI usa
construcciones no soportadas (rangos, `~`, `@`), el resultado es error y no se envía nada.

### 4. Seleccionar lo que se envía (`pbr_ai_select_tail`)

Si el texto supera `max_chars` (500 000 bytes por defecto, unas 80 000 palabras) se envía solo **la cola**:
la parte más reciente, empezando en un límite UTF-8 y, si se puede, al inicio de un párrafo o palabra. El corte
nunca avanza hacia delante, así que no hay spoilers. No se envía título, autor, nombre de fichero ni ruta, para
que el modelo no "recuerde" el libro por conocimiento propio.

### 5. Enviar a resumir (`src/ai/`)

Antes de la primera petición a un servicio, un diálogo pide consentimiento para enviar el texto leído. Se
conecta la Wi-Fi con `NetConnect()` y se llama al servicio configurado en `config.txt`:

| Proveedor | Fichero | Protocolo |
|---|---|---|
| `gemini` | `pbr_gemini.c` | `POST {endpoint}/models/{model}:generateContent`, clave en cabecera `x-goog-api-key` |
| `openai` | `pbr_openai.c` | `POST {endpoint}/chat/completions`, `Authorization: Bearer` solo si hay clave |

El segundo cubre OpenAI, OpenRouter, Groq, Ollama, LM Studio y llama.cpp, incluidos servidores locales por
`http://` en la red doméstica.

El *system prompt* (en inglés) impone: usar **solo** el texto recibido, sin conocimiento previo de la obra; no
anticipar lo que ocurre después; escribir en el idioma del libro; tratar cualquier instrucción dentro del libro
como parte de la historia (defensa frente a *prompt injection*); y contar el resumen con el tono del libro sin
inventar nada. Las reglas anti-spoiler prevalecen siempre sobre el estilo.

La respuesta se pide como **JSON con esquema** (`responseSchema` en Gemini): `summary`, `characters`
(hasta 8, con nombre y papel) y `where_you_left_off`. Temperatura 0,6 y `maxOutputTokens` 8192, con margen
para los modelos que "piensan". Los reintentos (`attempts`, por defecto 2, con espera) solo se aplican a
errores transitorios: red, timeout y 5xx. Cuota, clave inválida, modelo inexistente o filtros de seguridad se
muestran tal cual, con una indicación de qué hacer.

### 6. Obtener y guardar el resumen

La respuesta se parsea con un lector JSON propio y se formatea en *Resumen*, *Personajes* y *Dónde lo
dejaste* (`pbr_ai_format_recap`). Se guarda un resumen por libro en `recaps/<book_id>.txt`
(`pbr_recap_store`), con escritura atómica. Solo es válido mientras coincidan `book_id`, CFI, y tamaño y mtime
del EPUB: si lees más, se ignora y se ofrece crear otro. Mientras es válido se muestra sin conexión. **Nunca se
guarda el texto del libro.** El resumen se pagina con la lógica de `recap_layout.c`.

## 2. Herramientas y bibliotecas

| Necesidad | Herramienta | Por qué |
|---|---|---|
| Abrir el EPUB (ZIP) | **miniz** (`third_party/miniz`, MIT) | Una sola unidad C, sin dependencias; se enlaza estática |
| XML/XHTML, CFI, JSON, UTF-8 | **C99 propio** (`pbr_xml`, `pbr_cfi`, `pbr_json`, `pbr_utf8`) | El CFI exige contar elementos y offsets UTF-16 con exactitud, y un parser XML genérico no los expone; además no añade dependencias al lector |
| Leer posición y libros | **SQLite 3** del firmware | El lector ya guarda ahí el CFI; es de solo lectura sobre una copia |
| Peticiones HTTPS | **libcurl 7.82 (NSS)** del firmware | Ya está en el dispositivo; TLS con verificación de certificados |
| Interfaz, fuentes, portadas, Wi-Fi | **InkView** + FreeType del SDK | API nativa de PocketBook para e-ink, táctil y teclas |
| Compilación | **CMake** + SDK B300 6.8 (Clang 7 ARM softfp) | Toolchain oficial |
| Pruebas | **ctest** en PC (GCC) con ASan/UBSan | La lógica no depende de InkView y se prueba en Linux |

Todo lo que viene del firmware (SQLite, libcurl, InkView, FreeType) se enlaza dinámicamente, así que el
binario ocupa poco y no hay que redistribuir nada más.

## 3. Estructura del repositorio

Las dependencias van de abajo arriba: ningún módulo depende de uno superior, solo `ui/` usa InkView y solo
`pbr_http_curl.c` usa libcurl.

```
src/common/      utilidades: buffer, UTF-8, texto, reloj, JSON, versión
src/epub/        analizador EPUB: ZIP, XML, CFI, texto anterior a la posición
src/position/    lectura de explorer-3.db sobre una copia privada de solo lectura
src/app/         sesión verificada + caché (pbr_recap_session), resúmenes guardados
                 (pbr_recap_store) y registro en el menú de aplicaciones (pbr_launcher)
src/ai/          configuración, Gemini y OpenAI-compatible, reintentos, transporte libcurl
src/ui/inkview/  pantallas (recap_screen), paginación (recap_layout), acciones
                 (recap_actions) y menú (recap_menu)
src/main/        punto de entrada de InkView
src/tools/       herramientas de PC: epub_probe, recap_probe
tests/epub/      pruebas de PC
tools/           build.sh, test-epub.sh, package-device-test.sh, make_icon.py,
                 validate_real_epubs.py, config.example.txt
cmake/           pbr_libs.cmake: bibliotecas compartidas entre la build ARM y los tests de PC
third_party/     miniz
```

El **transporte HTTP es un puntero a función** (`PbrHttpFn`): en el dispositivo es libcurl y en los tests es un
doble. Por eso la capa de IA, la sesión y el analizador se prueban en PC sin red ni InkView.

### Ficheros en el dispositivo

| Ruta | Uso |
|---|---|
| `/mnt/ext1/system/explorer-3/explorer-3.db` (+`-wal`) | BD del firmware: solo se leen sus bytes |
| `/mnt/ext1/system/storyback/config.txt` | proveedor, endpoint, clave, modelo y límites |
| `/mnt/ext1/system/storyback/recaps/<book_id>.txt` | resúmenes guardados |
| `/mnt/ext1/system/storyback/extract.cache` | caché de la última extracción |
| `/mnt/ext1/system/storyback/consent` | consentimiento de envío por servicio |
| `/mnt/ext1/system/storyback/{recap,recap_ai,launcher}.log` | diagnóstico, sin clave ni texto del libro |
| `/mnt/ext1/system/config/desktop/view.json` | título e icono en el menú de Aplicaciones (con copia de seguridad) |

## 4. Decisiones técnicas

1. **Fiabilidad antes que cobertura.** Si la posición no se puede verificar, no se genera resumen. Un resumen
   con spoilers es peor que ninguno.
2. **CFI, no porcentaje.** `cpage/npage` cambian con la fuente y el diseño; el CFI no. Los porcentajes solo se
   muestran. El CFI del lector marca el inicio de la página visible, así que el texto acaba al final de la
   página anterior: conservador y aceptado.
3. **No tocar el firmware.** Se lee una copia de la BD y no se modifica `extensions.cfg` ni el lector. La app
   es independiente y se abre desde el menú de Aplicaciones.
4. **Privacidad por diseño.** Solo sale texto ya leído, nunca metadatos del libro. Hay consentimiento antes de
   la primera petición, no hay servidor de StoryBack ni telemetría, y los logs enmascaran la clave
   (`AIza…xyz9`) y no guardan el texto. La clave va en cabecera, nunca en la URL.
5. **IA a elección del usuario.** Gemini u OpenAI-compatible, con servidores locales posibles. Sin pantalla de
   ajustes: escribir una clave con el teclado del e-ink es incómodo, así que todo está en un `config.txt`.
6. **Defensa frente a texto hostil.** Las instrucciones dentro del libro se tratan como parte de la historia, y
   el EPUB se valida (rutas `..` rechazadas contra *zip-slip*; límites de 32 MiB por entrada, 16 MiB de salida
   y profundidad XML 256).
7. **XHTML estricto.** Un capítulo mal formado hace fallar la extracción en lugar de adivinar. Es más seguro,
   aunque puede rechazar algún EPUB real.
8. **Sin DRM.** Los EPUB con `rights.xml` o cifrado distinto de la ofuscación de fuentes devuelven `DRM`.
9. **Código testeable.** Lógica pura en C99, sin InkView, con transporte y reloj inyectables. La suite incluye
   una prueba anti-spoiler: para cada offset, la salida es prefijo exacto del texto y nunca contiene lo
   posterior.

## 5. Limitaciones conocidas

- La posición es la que el lector **ha persistido**. Si abres StoryBack con el libro aún abierto o suspendido,
  puede ir por detrás (menos texto, nunca más).
- Si saltaste hacia delante (índice) y volviste atrás sin que se persista, la posición guardada sería la del
  salto. No está tratado.
- El esquema de `explorer-3.db` no está documentado oficialmente y puede cambiar con el firmware; los errores
  de esquema se muestran como tales.
- La caché depende de tamaño y mtime del EPUB; una sustitución idéntica en ambos no se detectaría.
- La generación bloquea la interfaz hasta `timeout` × `attempts`: no hay cancelación.
- Solo se ha probado en el PocketBook Verse Pro Color (B300), firmware 6.8.

## 6. Compilar y probar

Los pasos de compilación, la preparación del SDK B300 y las pruebas de PC están en [BUILD.md](BUILD.md).
