# Launcher hito 1: archivos (zip, CHD, reconocimiento, carpeta de datos) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Que `ki_tool import <fuentes...> --data <dir>` acepte carpetas, zips, CHD e `.img`, reconozca cada pieza por contenido, deje una carpeta de datos normalizada con `library.json`, que `ki1 --data <dir>` arranque desde ella, y que el online deje de rechazar discos legítimos distintos (placa real vs MAME).

**Architecture:** Nuevo módulo `runtime/content/` sin SDL (lo comparten `ki_tool`, `ki1` y `ki_tests`): utilidades de huella, lectores de zip y CHD, escáner que clasifica candidatos y "biblioteca" que instala/lee la carpeta de datos. Dependencias externas por `FetchContent` con versión fija. El cambio de huella online se decide con datos reales (Task 5) antes de tocar `netplay` (Task 6).

**Tech Stack:** C++20, CMake + Ninja, toolchain clang de RetComM (ya usado), libchdr (BSD-3), miniz (MIT), nlohmann/json (MIT).

**Spec:** `docs/superpowers/specs/2026-12-09-launcher-design.md` (§4, §4.5, §9, §10 hito 1)

## Global Constraints

- Volcados, discos extraídos y carpetas de datos de prueba **nunca** entran al repo; las pruebas que los usan leen rutas por variable de entorno y se **saltan** (no fallan) si no existen.
- Reconocer **por contenido, nunca por nombre** (CRC32 de MAME para los 512 KB; tamaño + SHA1/etiqueta para el disco).
- El original de la persona nunca se modifica; todo se copia a la carpeta de datos.
- Carpeta de datos: `<datos>/roms/u98.bin`, `<datos>/roms/u10.bin … u13.bin, u33.bin … u36.bin`, `<datos>/disk/ki.raw`, `<datos>/disk/ki.ovl`, `<datos>/config/`, `<datos>/saves/`, `<datos>/library.json`.
- SHA1 crudo del `kinst.chd` de MAME: `a37a2c5e52ea936a715210d237874dd573bb002f`. SHA1 crudo del disco de la placa de este PC: `c867000d5d5fccf5e40f7f2ff4376f9f9460252c`. Tamaño de datos del disco: 131 076 608 bytes (256 008 sectores de 512).
- Revisión soportada: L1.5d (CRC `7b65ca3d`). Otras de la tabla de MAME: aceptadas con `"tested": false`.
- Modo normal sin `--data` y todo `pipeline.ps1` existente deben seguir igual (PNG/WAV de `smoke` idénticos).
- Licencias de terceros añadidas a `LICENSES/` (libchdr BSD-3, miniz MIT, nlohmann/json MIT).
- Mensajes al usuario en español.
- El proyecto todavía **no es un repositorio git**: los pasos "Commit" se ejecutan solo si el usuario lo inicializa; si no, el punto de control es que las pruebas pasen.

## Review Focus

1. **Rutas con tildes, ñ o espacios** (`C:\Users\Sebastián\Descargas\KI 1\`): todo abre archivos vía `std::filesystem::path` (en Windows, `_wfopen`/`std::ifstream(path)`), nunca `path.string().c_str()`. Prueba en Task 3.
2. **El mismo archivo dos veces** (suelto y dentro de un zip, o dos zips iguales): se deduplica por huella; no es error ni "duplicado conflictivo". Prueba en Task 3.
3. **CHD o zip corrupto/truncado**: mensaje claro con el nombre del archivo y el escaneo sigue con lo demás; nunca cuelga ni aborta. Prueba en Task 2 y 3.
4. **Reimportar sobre una carpeta de datos existente**: idempotente, y `disk/ki.ovl` (lo que escribió el juego) se conserva salvo que cambie el disco. Prueba en Task 4.
5. **Importación parcial** (solo `kinst.zip`, sin disco; luego el disco aparte): la segunda importación completa la primera en vez de reemplazarla. Prueba en Task 4.

---

### Task 1: Huellas compartidas y ejecutable de pruebas

**Files:**
- Create: `runtime/content/hash.h`, `runtime/content/hash.cpp` (CRC32 y SHA1)
- Create: `runtime/content/known.h`, `runtime/content/known.cpp` (tabla de piezas conocidas)
- Create: `tests/test_main.cpp` (mini-runner: macros `TEST`, `CHECK`, `SKIP`), `tests/test_hash.cpp`
- Modify: `tools/ki_tool.cpp` (usar `hash.h`/`known.h`, borrar `crc32_buf` y `kKnown` locales)
- Modify: `CMakeLists.txt` (biblioteca `ki_content`, ejecutable `ki_tests`, `enable_testing()` + `add_test(ki_tests ...)`)

**Interfaces:**
- Produces:
  - `uint32_t crc32(const uint8_t* d, size_t n, uint32_t crc = 0);`
  - `struct Sha1 { void update(const uint8_t*, size_t); std::array<uint8_t,20> final(); }; std::string to_hex(std::span<const uint8_t>);`
  - `enum class Part { Program, U10, U11, U12, U13, U33, U34, U35, U36 };`
  - `struct KnownRom { Part part; const char* mame_name; const char* revision; bool tested; uint32_t crc; };`
  - `const KnownRom* find_rom_by_crc(uint32_t crc);` (`nullptr` si no está)
  - `const char* part_file(Part)` → `"u98.bin"`, `"u10.bin"` …
  - `struct KnownDisk { const char* sha1; const char* origin; };` con las dos entradas de Global Constraints (`"MAME kinst.chd"`, `"placa real (con datos de operador)"`) y `const KnownDisk* find_disk_by_sha1(const std::string& hex);`
  - Macros de prueba: `TEST(nombre) { ... }`, `CHECK(expr)`, `SKIP("motivo")`; `ki_tests` devuelve 0 si ninguna falla (las saltadas no cuentan como fallo) e imprime `N ok, M saltadas, K fallidas`.

- [ ] **Step 1: Escribir las pruebas que fallan** en `tests/test_hash.cpp`:
  - `crc32_vector`: `crc32((const uint8_t*)"123456789", 9) == 0xCBF43926`.
  - `sha1_vectors`: `"abc"` → `a9993e364706816aba3e25717850c26c9cd0d89d`; cadena vacía → `da39a3ee5e6b4b0d3255bfef95601890afd80709`; un millón de `'a'` en trozos de 1000 → `34aa973cd4c4daa4f61eeb2bdbad27316534016f`.
  - `known_table`: `find_rom_by_crc(0x7b65ca3d)->part == Part::Program`, `->tested == true`, `revision == "L1.5d"`; `find_rom_by_crc(0xafedb75f)->tested == false`; `find_rom_by_crc(0x0577bb60)->part == Part::U36`; `find_rom_by_crc(0x12345678) == nullptr`; `find_disk_by_sha1("a37a2c5e…002f") != nullptr`.
- [ ] **Step 2: Compilar y ver que falla:** `cmake --build build --target ki_tests` → error de símbolos sin definir.
- [ ] **Step 3: Implementar** `hash.cpp` (SHA1 de FIPS 180-1, sin dependencias) y `known.cpp` con las 13 entradas que hoy están en `kKnown` de `ki_tool.cpp` (L1.5d `tested=true`; l14, l13, p47, l15di `tested=false`; los 8 DCS `tested=true`). Cambiar `ki_tool verify` para usar la tabla nueva (salida idéntica a la de hoy).
- [ ] **Step 4: Verificar:** `build\ki_tests.exe` → `… 0 fallidas`; `build\ki_tool.exe verify "..\killer instinct"` imprime lo mismo que antes del cambio (comparar con la salida guardada antes de tocar el archivo).
- [ ] **Step 5: Commit** (si hay git): `feat(content): huellas compartidas, tabla de piezas y ki_tests`.

### Task 2: Lectores de zip y CHD

**Files:**
- Create: `runtime/content/zip_reader.h/.cpp`, `runtime/content/chd_reader.h/.cpp`
- Create: `tests/test_readers.cpp`
- Create: `LICENSES/libchdr.txt`, `LICENSES/miniz.txt`
- Modify: `CMakeLists.txt` (`FetchContent` de miniz `3.0.2` y libchdr en un commit fijo; enlazar a `ki_content`)

**Interfaces:**
- Consumes: `Sha1`, `to_hex` (Task 1).
- Produces:
  - `struct ZipEntry { std::string name; uint64_t size; uint32_t crc; };`
  - `class ZipReader { public: bool open(const std::filesystem::path&, std::string* err); const std::vector<ZipEntry>& entries() const; bool extract(size_t index, std::vector<uint8_t>& out, std::string* err) const; bool extract_to_file(size_t index, const std::filesystem::path& dst, std::string* err) const; };`
  - `struct ChdInfo { uint32_t version; uint64_t logical_bytes; uint32_t hunk_bytes; std::string raw_sha1; };`
  - `bool chd_probe(const std::filesystem::path&, ChdInfo* out, std::string* err);` (lee solo la cabecera)
  - `bool chd_extract(const std::filesystem::path& chd, std::vector<uint8_t>& out, std::string* err, std::function<void(double)> progress = {});` — descomprime todo y **comprueba** que el SHA1 del resultado sea `raw_sha1`; si no, devuelve `false` con `"el CHD está dañado (SHA1 no coincide)"`.

- [ ] **Step 1: Pruebas que fallan** en `tests/test_readers.cpp` (las que usan volcados leen `KI_TEST_CD`, p. ej. `E:\ki arcade\cd`, y hacen `SKIP` si no está):
  - `zip_lists_mame_set`: `kinst.zip` tiene 9 entradas; la de `ki-l15d.u98` mide 524288 y su `crc == 0x7b65ca3d`; `extract` de esa entrada da un buffer cuyo `crc32` es `0x7b65ca3d`.
  - `chd_probe_header`: tras extraer `kinst.chd` de `kinst-chd.zip` a un temporal, `version == 5`, `logical_bytes == 131076608`, `raw_sha1 == "a37a2c5e52ea936a715210d237874dd573bb002f"`.
  - `chd_extract_matches_sha1`: `chd_extract` devuelve `true` y 131 076 608 bytes.
  - `chd_corrupt_is_error`: copia del CHD con 4 KB del medio puestos a cero → `chd_extract` devuelve `false` y `err` no vacío (sin colgarse).
  - `zip_truncated_is_error`: un zip cortado a la mitad → `open` devuelve `false` con `err` que contiene el nombre del archivo.
  - `not_a_zip`: un archivo de texto → `open` devuelve `false`.
- [ ] **Step 2: Compilar y ver que fallan.**
- [ ] **Step 3: Implementar.** `ZipReader` sobre la API `mz_zip_reader_*` de miniz (compilar miniz con `MINIZ_NO_ZLIB_COMPATIBLE_NAMES` para no chocar con el zlib de libchdr). `chd_reader` sobre `chd_open_file`/`chd_read` de libchdr (target estático `chdr-static`), leyendo hunk a hunk, alimentando `Sha1` y `progress`. Abrir rutas con `FILE*` obtenido por `_wfopen(path.c_str(), L"rb")` en Windows y pasarlo a `chd_open_core_file`/`mz_zip_reader_init_cfile` para soportar rutas con tildes. Copiar las licencias.
- [ ] **Step 4: Verificar:** `set KI_TEST_CD=E:\ki arcade\cd` y `build\ki_tests.exe` → `0 fallidas` y ninguna de estas pruebas saltada.
- [ ] **Step 5: Commit:** `feat(content): lectores de zip y CHD`.

### Task 3: Escáner (reconocer todo lo que la persona entregue)

**Files:**
- Create: `runtime/content/scan.h/.cpp`
- Create: `tests/test_scan.cpp`

**Interfaces:**
- Consumes: Task 1 y Task 2.
- Produces:
  - `enum class DiskFormat { Raw, Ultra64Img, Chd };`
  - `struct Found { std::string where; /* "kinst.zip › ki-l15d.u98" o ruta */ std::filesystem::path container; std::string entry; /* vacío si es archivo suelto */ };`
  - `struct RomHit { const KnownRom* rom; Found from; };`
  - `struct DiskHit { DiskFormat format; Found from; uint64_t data_offset; std::string raw_sha1; /* vacío hasta instalar si no es CHD */ const KnownDisk* known; };`
  - `struct ScanIssue { std::string where; std::string message; };`
  - `struct ScanResult { std::optional<RomHit> program; std::map<Part, RomHit> sound; std::optional<DiskHit> disk; std::vector<std::string> unknown_512k; std::vector<ScanIssue> issues; bool complete() const; std::vector<Part> missing() const; };`
  - `ScanResult scan(const std::vector<std::filesystem::path>& inputs);`

  Reglas: carpetas se recorren recursivamente; dentro de un zip se miran las entradas de 524288 bytes (CRC del directorio del zip, sin descomprimir) y las que terminen en `.chd`; un archivo de 524288 bytes se identifica por `crc32`; un archivo suelto se trata como disco si es `.chd` (por cabecera `MComprHD`), o si mide 131 076 608 bytes (crudo) o 131 076 608 + cabecera Ultra64 válida (`Disk::probe`). Si hay dos programas distintos se prefiere `tested == true` y se anota un issue `"hay dos versiones del programa; se usa L1.5d"`. Duplicados iguales se ignoran en silencio.

- [ ] **Step 1: Pruebas que fallan** en `tests/test_scan.cpp`:
  - `scan_mame_set` (`KI_TEST_CD`): `scan({cd/kinst.zip, cd/kinst-chd.zip})` → `complete()`, `program->rom->revision == "L1.5d"`, `sound.size() == 8`, `disk->format == DiskFormat::Chd`, `disk->known->origin == "MAME kinst.chd"`.
  - `scan_board_folder` (`KI_TEST_DUMPS`, p. ej. `E:\ki arcade\killer instinct`): `complete()`, `disk->format == DiskFormat::Ultra64Img`, `disk->data_offset == 13`.
  - `scan_renamed_and_accented`: copiar los 9 archivos de 512 KB de `kinst.zip` a un temporal `…\Sebastián ñ\x\` con nombres `a.bin … i.bin` → `program` y los 8 de sonido reconocidos.
  - `scan_duplicates_ok`: `scan({cd/kinst.zip, carpeta_con_los_mismos_archivos_sueltos})` → `complete()` e `issues.empty()`.
  - `scan_missing_one`: temporal con todo menos `u33-l1` → `!complete()`, `missing() == {Part::U33}`.
  - `scan_unknown_512k`: un archivo de 524288 bytes de ceros → aparece en `unknown_512k`, no rompe nada.
  - `scan_corrupt_zip_continues`: `scan({zip_truncado, cd/kinst.zip})` → `issues.size() == 1` y aun así `program` encontrado.
- [ ] **Step 2: Ver que fallan.**
- [ ] **Step 3: Implementar `scan`.**
- [ ] **Step 4: Verificar:** `build\ki_tests.exe` con `KI_TEST_CD` y `KI_TEST_DUMPS` → `0 fallidas`, `0 saltadas`.
- [ ] **Step 5: Commit:** `feat(content): escáner por contenido`.

### Task 4: Carpeta de datos, `ki_tool import` y `ki1 --data`

**Files:**
- Create: `runtime/content/library.h/.cpp`
- Create: `tests/test_library.cpp`
- Create: `LICENSES/nlohmann-json.txt`
- Modify: `tools/ki_tool.cpp` (comando `import`), `runtime/main.cpp` (opción `--data <dir>`), `CMakeLists.txt` (`FetchContent` de nlohmann/json `v3.11.3`)

**Interfaces:**
- Consumes: `ScanResult`, `scan`, lectores (Tasks 1–3).
- Produces:
  - `std::filesystem::path default_data_dir(const std::filesystem::path& exe_dir);` — `exe_dir/data` si existe `exe_dir/portable.txt`; si no `%LOCALAPPDATA%\KI1Recomp`.
  - `struct Library { std::string program_revision; bool program_tested; std::string disk_origin; std::string disk_sha1; uint64_t content_version = 1; std::filesystem::path root; std::filesystem::path rom() const; std::vector<std::filesystem::path> sound() const; std::filesystem::path disk() const; std::filesystem::path overlay() const; };`
  - `bool install(const ScanResult&, const std::filesystem::path& data_dir, Library* out, std::string* err, std::function<void(const char* step, double)> progress = {});`
  - `bool load_library(const std::filesystem::path& data_dir, Library* out, std::string* err);`
  - `library.json` (claves exactas): `{"format":1,"program":{"revision":"L1.5d","tested":true,"crc":"7b65ca3d"},"sound":{"u10":"b6cc155f",…},"disk":{"origin":"MAME kinst.chd","sha1":"a37a…"}}`.
  - CLI: `ki_tool import <fuente>... [--data <dir>]` imprime la lista ✅/❌ del diseño (§3, paso 2) en texto y termina con `Listo: <dir>` o `Faltan: …` (código 0 / 2). `ki1 --data <dir>` toma `rom`, `samples` y `disk` de la biblioteca y usa `<dir>/disk/ki.ovl` como overlay y `<dir>/saves` como saves; si falta `library.json`, error `"no hay biblioteca en <dir>: usa ki_tool import"`.

  Reglas de `install`: escribe a archivos `*.tmp` y renombra al final (una importación cortada no deja la biblioteca a medias); conserva las piezas ya instaladas que la nueva fuente no trae (importación parcial); si el `sha1` del disco cambia, mueve el `ki.ovl` anterior a `ki.ovl.bak` en vez de borrarlo.

- [ ] **Step 1: Pruebas que fallan** en `tests/test_library.cpp` (datos en un temporal):
  - `install_from_mame`: `install(scan(cd))` → existen los 9 `.bin` y `disk/ki.raw` de 131 076 608 bytes cuyo SHA1 es el de MAME; `load_library` devuelve lo mismo que `install`.
  - `install_board_equals_extract`: desde `KI_TEST_DUMPS`, `disk/ki.raw` tiene SHA1 `c867000d…252c` (igual a `ki_tool extract`).
  - `reinstall_keeps_overlay`: instalar, escribir un `disk/ki.ovl` de prueba, reinstalar la misma fuente → `ki.ovl` intacto.
  - `disk_change_backs_up_overlay`: instalar placa, crear `ki.ovl`, instalar MAME → existe `ki.ovl.bak`, no existe `ki.ovl`.
  - `partial_then_complete`: instalar solo `kinst.zip` → `load_library` ok con disco vacío y `import` devuelve código 2; luego instalar `kinst-chd.zip` → biblioteca completa con las ROMs de la primera vez.
  - `portable_dir`: `default_data_dir(tmp)` con `tmp/portable.txt` → `tmp/data`.
- [ ] **Step 2: Ver que fallan.**
- [ ] **Step 3: Implementar** `library.cpp`, `ki_tool import` y `ki1 --data`.
- [ ] **Step 4: Verificar:**
  - `build\ki_tests.exe` → `0 fallidas`.
  - `build\ki_tool.exe import "E:\ki arcade\cd" --data <tmp>\mame` → `Listo`.
  - `build\ki1.exe --data <tmp>\mame --headless --frames 1500 --screenshot 1500 <tmp>\mame.png --input-script tests\vs_smoke.txt` termina con código 0 (la imagen se compara en Task 5).
  - `pipeline.ps1 smoke` sigue dando los mismos hashes de PNG/WAV que antes.
- [ ] **Step 5: Commit:** `feat(content): carpeta de datos, ki_tool import, ki1 --data`.

### Task 5: Comparar el disco de la placa con el de MAME y decidir la huella online

**Files:**
- Modify: `tools/ki_tool.cpp` (comando `diskdiff <a> <b>`; acepta `.img`, `.raw`, `.chd` o carpeta de datos)
- Modify: `KI1_RECOMP.md` (§6 Hallazgos: resultado; §7 Decisiones: opción elegida), `docs/superpowers/specs/2026-12-09-launcher-design.md` (§4.5 cerrado)

**Interfaces:**
- Consumes: `chd_extract`, `Disk::probe` (Tasks 2 y existente).
- Produces: `diskdiff` imprime rangos de LBA distintos (`LBA 12-15 (4 sectores)`), el total, y para cada rango los primeros 64 bytes de ambos lados en hex+ASCII. Con `--ranges-only` imprime solo `inicio-fin` por línea (lo consume Task 6).

- [ ] **Step 1: Ejecutar** `ki_tool diskdiff "..\killer instinct\HD IMAGE\ki.img" <tmp>\mame` y guardar la salida en el scratchpad.
- [ ] **Step 2: Arrancar el juego con cada disco** (`ki1 --data <tmp>\placa` y `--data <tmp>\mame`, mismo `--input-script`, `--screenshot 1500`) y comparar las capturas y el WAV. Anotar si la partida simulada es idéntica.
- [ ] **Step 3: Clasificar los rangos.** Para cada rango, mirar qué es (auditorías, récords, ajustes: texto/contadores) leyendo los sectores y, si hace falta, con `KI_OPSTATS`/trazas IDE de qué LBA lee el juego al arrancar.
- [ ] **Step 4: Punto de control con el usuario.** Presentar: número de sectores distintos, qué contienen, y la opción recomendada del §4.5 (1: excluir zonas de operador y que el anfitrión imponga las suyas; 2: disco "de fábrica"). Si algún rango distinto es del juego (código o gráficos), **parar**: se trata como otra revisión del disco y Task 6 no se hace en este hito.
- [ ] **Step 5: Escribir** el resultado en `KI1_RECOMP.md` y cerrar §4.5 del diseño con la opción elegida y la lista exacta de rangos.
- [ ] **Step 6: Commit:** `docs: diferencias de disco placa vs MAME y huella online`.

### Task 6: Huella online sin zonas de operador y sincronizarlas al conectar (si Task 5 eligió la opción 1)

**Files:**
- Modify: `runtime/machine.h/.cpp` (`content_hash`, nueva `operator_blob`/`set_operator_blob`), `runtime/netplay.h/.cpp` (paquete nuevo), `runtime/content/known.h/.cpp` (`kOperatorRanges`)
- Modify: `tools/pipeline.ps1` (`Step-Net` con discos distintos), `KI1_RECOMP.md`

**Interfaces:**
- Consumes: la lista de rangos de Task 5.
- Produces:
  - `struct LbaRange { uint32_t first, last; }; extern const std::span<const LbaRange> kOperatorRanges;`
  - `content_hash()` mezcla el disco **saltando** `kOperatorRanges` (resto igual que hoy). Sube `KI_ABI_VERSION` y la versión de protocolo de `netplay` (`version 2`).
  - `std::vector<uint8_t> Machine::operator_blob() const;` (sectores de `kOperatorRanges` con el overlay aplicado, en orden) y `void Machine::set_operator_blob(const std::vector<uint8_t>&);` (los escribe como overlay **solo en memoria**, sin tocar el `ki.ovl` del invitado).
  - Netplay: tras `HELLO_ACK`, el anfitrión envía `OPDATA` en trozos de 1024 bytes `{offset u32, total u32, datos}` con reenvío hasta ack; el invitado no arranca el cuadro 0 hasta tener `total` bytes y que su SHA1 coincida con el que viene en `HELLO_ACK`. Tiempo máximo 10 s → error `"no llegaron los datos del anfitrión"`.

- [ ] **Step 1: Prueba que falla** en `tests/test_library.cpp`: `hash_ignores_operator`: dos máquinas cargadas desde la biblioteca de placa y la de MAME dan el mismo `content_hash()`; cambiar un byte fuera de `kOperatorRanges` lo cambia.
- [ ] **Step 2: Ver que falla.**
- [ ] **Step 3: Implementar** hash, blob y paquete `OPDATA`.
- [ ] **Step 4: Ampliar `Step-Net`**: anfitrión con `--data placa`, invitado con `--data mame`, 50 ms y 5 % de pérdida → capturas idénticas entre sí **y** a una partida local con `--data placa`. Ejecutar `pipeline.ps1 net` → pasa (los casos de hoy también).
- [ ] **Step 5: Verificar** `build\ki_tests.exe` → `0 fallidas`; `pipeline.ps1 smoke` sin cambios.
- [ ] **Step 6: Commit:** `feat(net): huella sin zonas de operador; el anfitrión las impone`.

### Task 7: Paso `import` en el pipeline y documentación

**Files:**
- Modify: `tools/pipeline.ps1` (`Step-Import`: importa `cd` y la placa a carpetas en `build\testdata\` y ejecuta `ki_tests` con `KI_TEST_CD`/`KI_TEST_DUMPS`), `.gitignore` (`build/testdata/` ya cubierto por `build/`; añadir `data/` y `portable.txt`)
- Modify: `KI1_RECOMP.md` (nueva fase "Launcher y distribución" con el hito 1 marcado; uso de `ki_tool import` y `ki1 --data`), `README.md` (cómo importar)

- [ ] **Step 1:** Añadir `Step-Import` y que `pipeline.ps1 all` lo incluya después de `build`.
- [ ] **Step 2: Verificar:** `pipeline.ps1 import` → `0 fallidas, 0 saltadas`; `pipeline.ps1 all` pasa entero.
- [ ] **Step 3:** Actualizar `KI1_RECOMP.md` y `README.md`.
- [ ] **Step 4: Commit:** `chore: pipeline import y documentación del hito 1`.
