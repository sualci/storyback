# StoryBack (antes PocketBook Recap) - Build (Fase 1.1)

Fecha: 2026-11-24
Objetivo: compilar un prototipo nativo InkView para PocketBook Verse Pro Color B300.

## 1) SDK y toolchain elegidos

- UI nativa: InkView (C)
- Build system: CMake
- SDK: PocketBook oficial `SDK-B300-6.8.7z`
- Toolchain CMake del SDK: `share/cmake/arm_conf.cmake`
- Compilador del SDK: `arm_conf.cmake` fija `arm-obreey-linux-gnueabi-clang` (Clang 7.0.0, comprobado en Fase 1.2). El SDK tambien incluye GCC 6.3.0, pero CMake no lo usa. El script `tools/build.sh` imprime la version de GCC (no la del compilador realmente usado).
- Arquitectura/ABI esperados: ARM 32-bit y GNU EABI por el triplet del compilador; softfp segun la referencia del ecosistema. Se debe confirmar en los atributos ELF del resultado.
- InkView: usar header y `libinkview` del SDK B300 6.8. Su SONAME/version exactos no se inspeccionaron porque el SDK no esta instalado aqui.
- Bibliotecas usadas por este prototipo: `inkview`, `freetype`, `pthread`, `m` y `dl`.

Motivo:
- El proyecto RSVP para Verse Pro Color descarga el SDK B300 6.8 oficial y usa este mismo archivo de toolchain.
- El release oficial separa SDK-B300 y SDK-B288. Para esta compilacion se usa B300; no se asume compatibilidad por compartir fabricante o familia de dispositivo.
- El builder `pocketbook-sdk-qt6` no se usa: no es evidencia de compatibilidad especifica para el B300.
- No se reutiliza el Dockerfile de RSVP: su licencia no esta confirmada y contiene descargas HTTP de paquetes binarios legacy.

El SDK se distribuye fuera del repositorio. La pagina publica del SDK no muestra una licencia del paquete; no se debe incluir ni redistribuir el archivo descargado.

## 2) Requisitos del entorno

Ejecutar en Linux o WSL2 con una distribucion Linux. Git Bash sobre Windows no puede ejecutar los binarios Linux del toolchain.

Requisitos:
- CMake 3.21 o posterior
- `make`
- `binutils` (`readelf`)
- El SDK PocketBook B300 6.8 extraido localmente
- `curl` y `7z` para descargar y extraer el archivo

## 3) Obtener el SDK oficial B300

Descargar exclusivamente el archivo B300 desde el release oficial de PocketBook:

```text
https://github.com/pocketbook/SDK_6.3.0/releases/download/6.8/SDK-B300-6.8.7z
```

El release indica que el SDK compila para firmware 6.8 o posterior; no se ha comprobado la version de firmware del dispositivo fisico. En Linux/WSL2, se puede descargar y extraer asi:

```bash
SDK_DIR="$HOME/.local/opt/pocketbook-sdk-b300-6.8"
mkdir -p "$SDK_DIR"
curl -fL \
  https://github.com/pocketbook/SDK_6.3.0/releases/download/6.8/SDK-B300-6.8.7z \
  -o "$HOME/SDK-B300-6.8.7z"
7z x "$HOME/SDK-B300-6.8.7z" -o"$SDK_DIR"
```

AVISO (comprobado en Fase 1.2): `7z` de Ubuntu 24.04 (p7zip 16.02) descarta los enlaces simbolicos del sysroot (`libm.so`, `libdl.so`...) y el enlace falla. Usar el 7-Zip oficial (`7zz`, https://www.7-zip.org/a/7z2301-linux-x64.tar.xz) con `7zz x -snl -snld -y SDK-B300-6.8.7z`. Quedan 16 enlaces de `etc/fonts/conf.d` ignorados (rutas absolutas a `/usr/share/fontconfig`), irrelevantes para compilar. Ver seccion 8.

Si el archivo crea un subdirectorio `SDK-B300`, usar esa carpeta como raiz. `POCKETBOOK_SDK_DIR` debe apuntar a la carpeta que contiene `share/cmake/arm_conf.cmake` y `usr/bin/arm-obreey-linux-gnueabi-gcc`.

No se clona el SDK dentro de `third_party` ni se descarga automáticamente desde el script de build.

## 4) Compilar

```bash
export POCKETBOOK_SDK_DIR="$HOME/.local/opt/pocketbook-sdk-b300-6.8"
chmod +x tools/build.sh
./tools/build.sh
```

Configuracion CMake equivalente:

```bash
SDK_BASE="$POCKETBOOK_SDK_DIR" cmake -S . -B build/cmake-b300-6.8 \
  -DCMAKE_TOOLCHAIN_FILE="$POCKETBOOK_SDK_DIR/share/cmake/arm_conf.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD/build"
cmake --build build/cmake-b300-6.8 --parallel 2
```

El script imprime la version del compilador, valida que el resultado sea ELF32/ARM y rechaza el atributo hard-float. Tambien lista atributos ELF y dependencias dinamicas, y comprueba que InkView aparezca entre ellas.

Salida esperada: `build/StoryBack.app`. La compilacion no demuestra por si sola funcionamiento en el B300.

## 5) Instalacion en PocketBook B300 (manual, sin instalador)

1. Conectar el PocketBook por USB.
2. Montar almacenamiento interno (`/mnt/ext1` en dispositivo).
3. Copiar `build/StoryBack.app` a la carpeta `applications` del dispositivo.
4. Expulsar de forma segura.

No se modifica:
- `extensions.cfg`
- asociaciones de formato
- lector original

## 6) Ejecucion

1. Abrir el menu de aplicaciones del PocketBook.
2. Ejecutar `StoryBack`.
3. Se abre la lista "Lecturas en curso". El flujo completo esta en `docs/ARCHITECTURE.md` (§1).

(La pantalla de prueba "Prototipo inicial" de la Fase 1 ya no existe.)

## 7) Notas de compatibilidad

- La seleccion del SDK B300 6.8 esta respaldada por el flujo de build publicado para RSVP Reader B300; PocketBook Recap aun necesita compilarse y probarse.
- El ABI esperado es ARM softfp. Revisar la salida `readelf` generada por el script antes de instalar.
- El binario debe validarse en hardware fisico (pantalla, input tactil, teclas, cierre).
- Si el launcher no detecta la app, revisar extension `.app`, permisos y ruta de copia.
- No usar el payload B288 para sustituir el B300.

## 8) Resultados reales de la compilacion (Fase 1.2, 2026-11-24)

### Entorno
- Host: Windows + WSL2, Ubuntu 24.04.5 LTS (`Ubuntu-24.04`), usuario no root.
- Herramientas del host: CMake 3.28.3, GNU Make (gmake), binutils/`readelf` de Ubuntu 24.04.
- SDK: `SDK-B300-6.8.7z` oficial (release `6.8` de `pocketbook/SDK_6.3.0`; 566636076 bytes; SHA-256 `7c4062ff329bfbbb7d74fea5eeadf5a55f477aa6b2260d38f068b875357b5ee8`). No se uso B288.
- Ruta del SDK: `~/.local/opt/pocketbook-sdk-b300-6.8`. Estructura verificada: `share/cmake/arm_conf.cmake`, `usr/bin/arm-obreey-linux-gnueabi-{gcc,clang}`, sysroot `usr/arm-obreey-linux-gnueabi/sysroot`, `sysroot/usr/local/include/inkview.h`, `sysroot/usr/local/lib/libinkview.so`, `sysroot/usr/lib/libfreetype.so.6`. Coincide con las rutas de `CMakeLists.txt`.
- Compilador realmente usado: Clang 7.0.0, target `arm-obreey-linux-gnueabi` (el que fija `arm_conf.cmake`). Flags del SDK en Release: `-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp -fsigned-char`. GCC del SDK: 6.3.0 (Buildroot 2017.05), no usado por CMake.

### Preparacion necesaria (no incluida en el SDK)
1. `sudo apt install build-essential cmake make binutils git curl unzip libc6-i386 p7zip-full`.
2. `arm_conf.cmake` tiene rutas fijas `/BUILD/SDK-B300-6.8`: `sudo mkdir -p /BUILD && sudo ln -sfn ~/.local/opt/pocketbook-sdk-b300-6.8 /BUILD/SDK-B300-6.8`.
3. El clang x86-64 del SDK requiere `libtinfo.so.5`, que Ubuntu 24.04 no trae (solo la 6; un enlace simbolico a la 6 falla por versionado de simbolos). Se extrajo `libtinfo5_6.3-2ubuntu0.3_amd64.deb` (archivo oficial de Ubuntu) con `dpkg-deb -x` y se copio `libtinfo.so.5*` a `<SDK>/usr/lib/` (sin instalar nada en el sistema). `tools/build.sh` ya exporta `LD_LIBRARY_PATH=<SDK>/usr/lib`. Ese cambio es local a la copia del SDK, no esta en este repositorio.
4. Extraccion con `7zz -snl -snld` (ver seccion 3).

### Compilacion
Comando: `bash tools/build.sh` (sin modificar el script ni `CMakeLists.txt`). Resultado: OK, 2 ficheros C compilados, sin errores ni avisos de compilador. Avisos de `gmake` "Clock skew" por compilar sobre `/mnt/c` (NTFS); no afectan al resultado.

Binario: `build/PocketBookRecap.app`, 5628 bytes, SHA-256 `34ce001edf682ecd54b380852de77b7b1c0d2af813095eff981b875f57fcc987`.

### Verificacion con `readelf`
- Clase: ELF32, little endian, tipo EXEC.
- Machine: ARM. Flags `0x5000200`, Version5 EABI, soft-float ABI.
- Atributos: Cortex-A8, arch v7, Thumb-2, `Tag_FP_arch: VFPv3`, NEONv1. No aparece `Tag_ABI_VFP_args` (no hay convencion hard-float); coherente con `-mfloat-abi=softfp`.
- Interprete: `/lib/ld-linux.so.3`.
- NEEDED: `libinkview.so`, `libfreetype.so.6`, `libpthread.so.0`, `libm.so.6`, `libdl.so.2`, `libc.so.6`.
- Version de simbolos requerida de glibc: `GLIBC_2.4`.
- Simbolos InkView importados: `InkViewMain`, `ClearScreen`, `DrawRect`, `FillArea`, `DrawTextRect`, `OpenFont`, `CloseFont`, `SetFont`, `iv_get_default_font`, `FullUpdate`, `CloseApp`, `ScreenWidth`, `ScreenHeight`, `PanelHeight`.
- RPATH embebido: `/BUILD/SDK-B300-6.8/.../sysroot/usr/local/lib:/home/clara/.local/opt/.../sysroot/usr/local/lib`. Son rutas del host de compilacion; no existen en el dispositivo y no afectan a la resolucion de `libinkview.so` alli.

### Pendiente / no verificado
- Prueba manual del usuario en el B300 fisico (2026-11-24): la app se abre, muestra la pantalla de prueba y, segun el usuario, "funciona todo" (cierre y resto de interaccion basica). No se registraron resultados individuales por prueba T1-T6; suspension/reanudacion no confirmada explicitamente.
- El script no comprueba el SONAME ni la version de `libinkview.so` del firmware del dispositivo.
- Ejecucion, pantalla, tactil, teclas y cierre en el B300 fisico. Esta compilacion no demuestra compatibilidad con el dispositivo.
- Nada se ha instalado en el PocketBook ni se ha tocado `extensions.cfg`.

## Pruebas en PC (host)

Ejecutar en WSL: `bash tools/test-epub.sh` (compila en `build/tests-epub` y ejecuta ctest: `epub`, `epub_probe`, `ai` y, si hay SQLite, `recap`). Ver `docs/ARCHITECTURE.md` (§2).

Las bibliotecas (`pbr_epub`, `pbr_ai`, `pbr_recap_core`) se definen una sola vez en `cmake/pbr_libs.cmake` y las usan tanto `CMakeLists.txt` (ARM) como `tests/epub/CMakeLists.txt` (PC).

Test `recap` sin `libsqlite3-dev`: copiar solo `sqlite3.h` del SDK a una carpeta aparte y pasar
`-DSQLite3_INCLUDE_DIR=<esa carpeta> -DSQLite3_LIBRARY=/usr/lib/x86_64-linux-gnu/libsqlite3.so.0`.
No apuntar `SQLite3_INCLUDE_DIR` al `usr/include` del sysroot ARM: arrastra las cabeceras de libc de ARM
(p. ej. `struct stat` de 32 bits) y el test de guardado falla en PC aunque el codigo sea correcto.

`tools/build.sh` solo compila la app (`build/StoryBack.app`). La app de prueba `PocketBookRecapProbe.app` y el `epub_probe` ARM de las Fases 3.2/3.3 se eliminaron (2026-11-25): "Detalles técnicos" de la app cubre esa prueba. `epub_probe` sigue existiendo como herramienta de PC.
