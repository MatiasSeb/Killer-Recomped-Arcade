# Launcher hito 4: publicación (GitHub Actions, Releases, aviso de actualización) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Cada etiqueta `v*` en GitHub compila un `ki1.exe` oficial (solo intérprete, sin nada del juego) y lo publica en Releases en un zip; el launcher muestra versión + commit y avisa cuando hay una versión nueva; el README explica a un jugador cómo empezar.

**Architecture:** El CI usa el mismo toolchain que el PC de desarrollo (llvm-mingw `20260616`, clang 22.1.8) y SDL 3.4.10 compilado desde la fuente por FetchContent, así el exe oficial es reproducible. La consulta de versiones usa WinHTTP (viene con Windows) en un hilo, y la lógica (leer el JSON, comparar versiones) es pura y se prueba en `ki_tests`.

**Spec:** `docs/superpowers/specs/2026-12-09-launcher-design.md` §7, §8, §10 hito 4.

## Global Constraints

- Nunca ROMs, disco, código generado ni capturas en el repo ni en el zip. El exe oficial se compila con `KI_USE_GENERATED=OFF` (`rec_empty.cpp`).
- `project(VERSION)` de CMake es la versión; la etiqueta debe ser `v<esa versión>` o el CI falla antes de publicar.
- Aviso de actualización: API pública de GitHub, User-Agent genérico (`KI1Recomp`), sin datos personales; se puede apagar (`[launcher] check_updates = 0`); nunca descarga ni instala nada.
- El build local actual (toolchain con SDL precompilado, `generated/`) sigue funcionando igual: `smoke`, `net`, `ui` sin cambios.
- Subir a GitHub (push) y publicar una Release se hace solo con el OK del usuario.

## Rulings de entrada

- La spec dice "MSVC"; se usa llvm-mingw (el mismo compilador que el desarrollo). Todos los jugadores usan el mismo exe oficial, así que el compilador no afecta a la compatibilidad online; MSVC exigiría portar opciones `-O1 -w` y probar otro compilador.
- Fuente de la interfaz: Roboto (Apache-2.0, hito 2) en vez de Noto/OFL de la spec §8; ya está en `LICENSES/`.

### Task 1: Versión, commit y protocolo en el exe
- CMake: `KI1_COMMIT` (por defecto `git rev-parse --short HEAD`, o `-DKI1_COMMIT=`), `KI1_REPO` = `MatiasSeb/Killer-Recomped-Arcade`; definiciones para `ki1`.
- `netplay.h`: `int net_protocol_version();`.
- Acerca de: "Versión 0.1.0 (fd8f649) · protocolo online 2" y enlace al repo.
- Verificar: captura `launcher_acerca.png`.

### Task 2: Aviso de actualización
**Files:** `runtime/ui/update_check.{h,cpp}`, `tests/test_update.cpp`, `runtime/ui/launcher.cpp`, `runtime/ui/strings.h`.
- `struct ReleaseInfo { std::string tag, url; }; bool parse_latest_release(const std::string& json, ReleaseInfo*); int compare_versions(const std::string& a, const std::string& b); bool is_newer(const std::string& current, const std::string& tag);`
- `class UpdateCheck { void start(const std::string& repo); bool done() const; std::optional<ReleaseInfo> newer(const std::string& current) const; }` (WinHTTP, 5 s, en un hilo; error → sin aviso).
- Pruebas (RED primero): `compare_versions` (`v0.10.0` > `0.9.3`, `0.1.0` == `v0.1.0`, `0.1.0` < `0.1.1`), `parse_latest_release` con un JSON de ejemplo (tag y url; borrador/prerelease → false; JSON roto → false).
- Launcher: franja "Hay una versión nueva: vX — Descargar" (abre la página de la Release); casilla en Acerca de "Buscar actualizaciones al abrir" (`launcher.check_updates`). `KI_UPDATE_FAKE=<tag>` para la captura.

### Task 3: SDL3 desde la fuente y build oficial
- CMake: `option(KI_FETCH_SDL3)`; si está o si `find_package(SDL3)` falla → FetchContent `release-3.4.10` estático. `option(KI_USE_GENERATED ON)`.
- Verificar: build aparte `build-ci` con `-DKI_FETCH_SDL3=ON -DKI_USE_GENERATED=OFF`: `ki_tests` verde y `ki1 --headless --frames 600` termina; el exe no depende de DLL de SDL.

### Task 4: GitHub Actions
- `.github/workflows/build.yml`: en push a `main`, PR y etiquetas `v*`: llvm-mingw `20260616`, ninja, configure como Task 3, build, `ki_tests`, zip `KI1Recomp-<versión>-windows-x64.zip` (ki1.exe, ki_tool.exe, README.md, LICENSE, LICENSES/, game.example.ini), artefacto; en etiqueta: comprobar `v<versión>` y crear la Release con el zip.

### Task 5: README para jugadores y docs
- README: descargar de Releases, aviso de SmartScreen ("Más información → Ejecutar de todas formas"), asistente, controles por defecto, F10, online (hoy por línea de comandos; código de sala en el hito 3), qué volcados sirven; sección "Desarrollo" debajo.
- `KI1_RECOMP.md`: hito 4 ✅.

### Task 6: Commit, push y CI
- Commit; con OK del usuario, push; ver la ejecución por la API pública de Actions; con OK, etiqueta `v0.1.0`.
