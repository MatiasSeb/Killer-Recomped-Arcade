# Launcher hito 2: launcher Dear ImGui dentro de ki1.exe Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Abrir `ki1.exe` sin argumentos muestra un launcher (asistente de primera vez y pestañas Jugar / Controles / Video y sonido / Archivos / Acerca de); "Jugar" pasa al juego en la misma ventana y al salir se vuelve al launcher; el menú F10 se dibuja con ImGui y comparte los paneles del launcher.

**Architecture:** Los ajustes salen de `Host` a un `Settings` propio (carga/guarda `game.ini`, calcula los DIP, captura de botones), que usan por igual el launcher y el F10. Una capa `ui/` envuelve Dear ImGui (backends SDL3 + SDL_Renderer3), el tema (colores del F10 actual como constantes) y la tabla de textos. El launcher es un bucle propio sobre la misma ventana; la partida corre en una función `run_game()` que se puede llamar varias veces en el mismo proceso.

**Tech Stack:** C++20, SDL3 (ya usado), Dear ImGui v1.91.9b (MIT, `FetchContent`), fuente Roboto-Medium incluida en el repo de ImGui (Apache-2.0), módulos `content/` del hito 1.

**Spec:** `docs/superpowers/specs/2026-12-09-launcher-design.md` (§2, §3, §4.3, §5, §9, §10 hito 2)

## Global Constraints

- Un solo `ki1.exe`. **Con cualquier argumento** (`--host`, `--join`, `--smoke`, `--headless`, `--data`, ...) se salta el launcher y se comporta como hoy; `pipeline.ps1 smoke` y `net` deben seguir dando lo mismo (smoke PNG `98106415…`, WAV `247288b0…`).
- El launcher arranca solo sin argumentos (o con `--launcher`). Nunca en `--headless`.
- Textos en español, en una tabla (`ui/strings`), con tildes y ñ (la fuente las tiene). Etiquetas en mayúscula inicial y cortas, como el F10 actual ("Pantalla completa", "Escalado entero"); valores en minúscula ("suave", "nítido", "sí"/"no").
- Carpeta de datos: la de `default_data_dir()` del hito 1 (`%LOCALAPPDATA%\KI1Recomp`, o `.\data` con `portable.txt`). El `game.ini` del launcher vive en `<datos>/config/game.ini`, creado desde la plantilla `config/game.example.ini` incrustada en el exe.
- Manejable con ratón, teclado **y mando** (navegación de ImGui por mando).
- En red (`--host`/`--join`) el F10 sigue deshabilitado, como hoy.
- Licencias nuevas en `LICENSES/`: Dear ImGui (MIT), Roboto (Apache-2.0).
- Rutas: todo archivo se abre como ruta Unicode (`fopen_u`), también en el runtime del juego (cierra la ruling del hito 1).
- El proyecto no es repositorio git: los pasos "Commit" se omiten salvo que el usuario lo inicialice.

## UI checklist (patrones leídos del menú F10, `runtime/main.cpp:414-667`)

La familia es de un solo miembro (el F10 es la única UI): nada es convención contada; lo que sigue es la referencia, que manda en forma y comportamiento.

- **Marco**: panel oscuro translúcido `(0,0,0,205)` con borde naranja `(200,120,30)`; título en ámbar `(255,190,60)` en mayúsculas → `ui/theme.h`: `kPanelBg`, `kPanelBorder`, `kTitle`.
- **Fila seleccionada**: barra `(120,40,20)`, texto blanco; etiquetas normales gris claro `(210,210,210)`; valores azulados `(150,190,230)`, seleccionados `(255,220,120)`; botón en captura `(255,220,80)` → `kSelBar`, `kText`, `kValue`, `kValueSel`, `kCapture`.
- **Ayuda** al pie en gris `(150,150,150)`; **aviso** (toast) en verde `(120,255,120)`, 2,5 s → `kHelp`, `kToast`; el toast es una pieza compartida (`ui::toast(msg)`), no uno por pantalla.
- **Filas etiqueta + valor**; izquierda/derecha cambian el valor, Enter/A acepta, Esc/B vuelve, Start/Guide/F10 cierra. En ImGui: `Combo`/`SliderInt`/`Checkbox` con navegación por mando; Esc/B = volver.
- **Remapeo**: un botón captura "pulsa tecla/botón"; Esc cancela, Supr deja libre; una tecla/botón por acción dentro del mismo jugador; el mando usado pasa a ser el del jugador → misma lógica, movida a `Settings::capture()`.
- **Guardar** explícito ("Guardar en game.ini") con toast "Guardado en …"/"No se pudo guardar"; el launcher guarda al cambiar de pestaña y al salir (no hay "guardar" que olvidar), el F10 conserva su botón.
- **Tema**: el proyecto no tiene archivo de tema; los colores son literales en `menu_draw`. Propuesta (aplicada): un único `ui/theme.h` con estas constantes y `ui::apply_style()` que las pasa al estilo de ImGui; `menu_draw` deja de existir.

## Review Focus

1. **Cambiar tamaño de ventana, pantalla completa o DPI** en el launcher y al volver del juego: ImGui se ve entero y nítido; la presentación lógica 320×240 del juego no se queda puesta en el launcher ni al revés. Prueba en Task 4 (captura tras redimensionar).
2. **Solo mando, sin ratón**: el asistente y todas las pestañas se recorren y se usan con el D-pad/A/B. Prueba manual guiada en Task 6 (lista de pasos) + `NavEnableGamepad` comprobado en Task 3.
3. **Cerrar la ventana durante la importación**: no cuelga ni deja `library.json` a medias (la importación corre en un hilo que se espera al salir; `install` ya escribe atómico). Prueba en Task 5.
4. **Esc en el remapeo** cancela la captura y no cierra el launcher ni el juego; una tecla repetida se quita del botón anterior del mismo jugador. Prueba en Task 2.
5. **Carpeta de datos sin permiso de escritura o disco lleno**: mensaje en pantalla con la ruta, nunca un cierre. Prueba en Task 5.

---

### Task 1: Rutas Unicode en el juego

**Files:**
- Modify: `runtime/disk.cpp` (abrir con `fopen_u(path_from_utf8(...))`), `runtime/dcs.cpp:57`, `runtime/machine.cpp` (carga de U98 si usa `fopen`), `runtime/main.cpp` (argumentos de ruta por `CommandLineToArgvW` en Windows; `MachinePaths` y `--data` en UTF-8 con `path_to_utf8`)
- Modify: `runtime/content/fsutil.{h,cpp}` (mover aquí `exe_dir()` desde `tools/ki_tool.cpp`; añadir `std::vector<std::string> utf8_args(int argc, char** argv)`)
- Test: `tests/test_unicode.cpp`

**Interfaces:**
- Produces: `std::filesystem::path exe_dir();` · `std::vector<std::string> utf8_args(int argc, char** argv);` (en Windows desde `GetCommandLineW`, en UTF-8). Convención: **toda** ruta `std::string` del runtime es UTF-8.

- [ ] **Step 1: Prueba que falla** `disk_opens_accented_path`: copiar `build/testdata/placa/disk/ki.raw` (o el de `KI_TEST_DUMPS` instalado en un temporal) a `<tmp>/Sebastián ñ/ki.raw`; `Disk d; d.open(path_to_utf8(p), "", &err)` devuelve `true` y `d.sectors() == 256009`. (`ki_tests` pasa a enlazar `runtime/disk.cpp` con `fopen_u`.)
- [ ] **Step 2: Ver que falla.**
- [ ] **Step 3: Implementar.** `Disk::probe/open/flush_overlay`, `Dcs::load_roms` y la carga de la ROM usan `fopen_u(path_from_utf8(s), mode)`. `main()` toma los argumentos de `utf8_args`. `Host::init` con `--data`: `path_to_utf8(lib.rom())` etc. (sin `path::string()`).
- [ ] **Step 4: Verificar:** `ki_tests` → 0 fallidas; `pipeline.ps1 smoke` = PNG/WAV de siempre; `ki1 --data "<tmp>\Sebastián ñ\datos" --headless --frames 300` termina con código 0 (copia de `build\testdata\placa` en esa carpeta).

### Task 2: `Settings`: ajustes fuera de `Host`

**Files:**
- Create: `runtime/settings.h`, `runtime/settings.cpp`
- Modify: `runtime/main.cpp` (Host usa `Settings settings_`; borra `load_bindings`, `save_settings`, `volume_`, `fullscreen_`, `filter_linear_`, `integer_scale_`, `scanlines_`, `pl_` pasan a `settings_`; el cálculo de DIP de `Host::init` pasa a `Settings::dsw()`; `menu_capture` pasa a `Settings::capture`)
- Modify: `CMakeLists.txt` (`ki_tests` enlaza `SDL3::SDL3` y `runtime/settings.cpp`)
- Test: `tests/test_settings.cpp`

**Interfaces:**
- Produces (en `settings.h`; mueve `B_*`, `kButtonKeys`, `kButtonBits`, `kDefault*`, `PadBinding`, `PlayerMap` desde `main.cpp`):
  ```cpp
  struct GameDips { int blood_level = 3; bool blood_white = false, finishing = true, demo_sounds = true, warning = true, free_play = true; uint32_t coinage_bits = 0x3E00; };
  struct Settings {
      int volume = 100;  bool fullscreen = false, filter_linear = false, integer_scale = true, vsync = false, pace = true;
      int scanlines = 0, scale = 3, deadzone = 12000;
      GameDips game;  PlayerMap players[2];
      void load(const Ini& ini);
      bool save(const std::string& ini_path) const;     // Ini::update_file, solo claves que maneja
      uint32_t dsw() const;                              // mismos bits que Host::init hoy
      void reset_bindings(int player);
      enum class Capture { Ignored, Done, Cancelled };
      Capture capture(const SDL_Event& e, int player, int button, const std::vector<SDL_Gamepad*>& pads);
      std::string key_label(int p, int b) const;  std::string pad_label(int p, int b) const;
  };
  ```
- [ ] **Step 1: Pruebas que fallan** en `tests/test_settings.cpp`:
  - `dsw_defaults_match_old`: `Settings s; s.load(Ini de config/game.example.ini)` → `s.dsw() == 0xFFFFF1FFu`.
  - `dsw_blood_white_off_finishers`: `blood_white = true, finishing = false` → `dsw() == (0xFFFFF1FFu & ~0x20u & ~0x8u)`.
  - `save_roundtrip_is_identical`: copiar `config/game.example.ini` a un temporal; `load` + `save` sin cambios → bytes idénticos al original.
  - `save_changes_only_volume`: `volume = 150` + `save` → el archivo difiere del original solo en la línea `volume`.
  - `capture_escape_cancels`: evento `SDL_EVENT_KEY_DOWN` con `SDL_SCANCODE_ESCAPE` → `Capture::Cancelled` y el binding sin cambio.
  - `capture_steals_duplicate_key`: P1 botón 0 = `U`; capturar `U` para el botón 3 → botón 3 = `U`, botón 0 = `SDL_SCANCODE_UNKNOWN`, P2 intacto.
  - `capture_delete_clears`: `SDL_SCANCODE_DELETE` → tecla y mando del botón vacíos, `Capture::Done`.
- [ ] **Step 2: Ver que fallan.**
- [ ] **Step 3: Implementar** `settings.cpp` moviendo el código de `main.cpp` (mismas claves de ini, mismos valores por defecto) y cambiar `Host` para usarlo.
- [ ] **Step 4: Verificar:** `ki_tests` → 0 fallidas; `pipeline.ps1 smoke` sin cambios; `KI_MENU_SHOT=300:<tmp>\m ki1` sigue produciendo las 3 capturas iguales a las de antes del cambio (comparar hashes tomados antes de tocar `main.cpp`).

### Task 3: Capa ImGui, tema y textos

**Files:**
- Create: `runtime/ui/imgui_layer.{h,cpp}`, `runtime/ui/theme.h`, `runtime/ui/strings.{h,cpp}`
- Create: `LICENSES/imgui.txt`, `LICENSES/roboto.txt`
- Modify: `CMakeLists.txt` (`FetchContent` imgui `v1.91.9b`; biblioteca `ki_imgui` con `imgui*.cpp` + `backends/imgui_impl_sdl3.cpp` + `backends/imgui_impl_sdlrenderer3.cpp`; generar en configuración `build/generated_ui/roboto_font.h` con `file(READ ... HEX)` desde `misc/fonts/Roboto-Medium.ttf`, y `game_example_ini.h` desde `config/game.example.ini`)
- Test: `tests/test_strings.cpp`

**Interfaces:**
- Produces:
  - `namespace ui { bool init(SDL_Window*, SDL_Renderer*); void shutdown(); bool process_event(const SDL_Event&); void begin_frame(); void end_frame(); void apply_style(); void toast(const std::string&); void draw_toast(); }` — `begin_frame` guarda y quita la presentación lógica del renderer; `end_frame` dibuja y la restaura. Tamaño de fuente = 18 px × escala de contenido de la pantalla (`SDL_GetWindowDisplayScale`), se recarga al cambiar.
  - `theme.h`: `constexpr ImU32`/`ImVec4` `kPanelBg, kPanelBorder, kTitle, kSelBar, kText, kValue, kValueSel, kCapture, kHelp, kToast` con los valores del checklist.
  - `enum class S { ... };  const char* tr(S id);` con todas las cadenas del launcher y del F10 (español).
  - `extern const unsigned char kGameExampleIni[]; extern const size_t kGameExampleIniSize;`
- [ ] **Step 1: Prueba que falla** `strings_complete`: para cada `S` desde 0 hasta `S::Count`, `tr(id)` no es nulo ni vacío; `tr(S::Fullscreen) == std::string("Pantalla completa")`. `embedded_ini_matches_template`: `kGameExampleIni` es byte a byte igual a `config/game.example.ini`.
- [ ] **Step 2: Ver que fallan.**
- [ ] **Step 3: Implementar.** ImGui con `ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad`, sin `imgui.ini` (`io.IniFilename = nullptr`). Fuente Roboto incrustada con rango Latin-1.
- [ ] **Step 4: Verificar:** `ki_tests` → 0 fallidas; el exe compila sin advertencias nuevas.

### Task 4: F10 en ImGui con paneles compartidos

**Files:**
- Create: `runtime/ui/panels.{h,cpp}`
- Modify: `runtime/main.cpp` (borra `Menu`, `menu_rows`, `menu_event`, `menu_change`, `menu_draw`; el F10 llama a `ui::` y `panels::`; `present()` dibuja ImGui encima cuando el menú está abierto; `KI_MENU_SHOT` captura con el nuevo menú)

**Interfaces:**
- Consumes: `Settings` (Task 2), `ui::` y `tr()` (Task 3).
- Produces:
  - `namespace panels { struct Ctx { Settings& s; const std::vector<SDL_Gamepad*>& pads; bool has_audio; }; void video_audio(Ctx&); void controls(Ctx&, int& capture_player, int& capture_button); void operator_dips(Settings&); }` — cada uno dibuja su bloque y aplica el cambio al momento en `Settings`; quien lo llama aplica vídeo/audio (`Host::apply_video`, ganancia de audio).
  - F10: ventana ImGui centrada con pestañas "Video y sonido" / "Controles" + botones "Reiniciar el juego", "Guardar en game.ini", "Volver al juego" (y "Salir al launcher" cuando el juego vino del launcher; Task 6 lo conecta).
- [ ] **Step 1:** Antes de tocar nada, guardar los hashes de `KI_MENU_SHOT` y de `smoke` (ya conocidos: smoke PNG `98106415…`).
- [ ] **Step 2: Implementar** el F10 en ImGui. Esc/B: si hay captura, la cancela; si no, cierra el menú. F10/Start/Guide cierra.
- [ ] **Step 3: Verificar visualmente:** `KI_MENU_SHOT=300:<tmp>\m` produce `m_main.png` y `m_ctrl.png` con el menú ImGui (revisarlas a ojo: textos completos, tildes visibles, colores del tema); después de `SDL_SetWindowSize` a 1600×900 en la prueba (`KI_MENU_SHOT_SIZE=1600x900`) la captura sigue entera (Review Focus 1).
- [ ] **Step 4: Verificar** `pipeline.ps1 smoke` y `net` sin cambios (el menú no toca la simulación).

### Task 5: Launcher: asistente, pestañas e importación en segundo plano

**Files:**
- Create: `runtime/ui/launcher.{h,cpp}`, `runtime/ui/import_job.{h,cpp}`
- Test: `tests/test_launcher.cpp`

**Interfaces:**
- Consumes: `scan`, `install`, `load_library`, `default_data_dir`, `Library` (hito 1); `Settings`, `panels`, `ui`.
- Produces:
  - `enum class StartScreen { Wizard, Main }; StartScreen decide_start(const std::filesystem::path& data_dir);` — `Main` si `load_library` funciona y `complete()`; si no, `Wizard`.
  - `bool ensure_config(const std::filesystem::path& data_dir, std::string* err);` — crea `<datos>/config/game.ini` desde `kGameExampleIni` si no existe; no toca uno existente.
  - `class ImportJob { public: void start(std::vector<std::filesystem::path> src, std::filesystem::path data); bool running() const; double progress() const; std::string step() const; bool finished(Library* out, std::string* err); void wait(); };` — corre `scan`+`install` en un `std::thread`; `~ImportJob` hace `wait()`.
  - `struct LaunchRequest { enum Kind { None, Play, Quit } kind = None; };`
  - `class Launcher { public: Launcher(SDL_Window*, SDL_Renderer*, std::filesystem::path data_dir); LaunchRequest run(); void show_error(const std::string&); };` — bucle propio hasta Jugar o cerrar. Pantallas: asistente (Bienvenida → Tus archivos [botón "Elegir carpeta o archivo…" con `SDL_ShowOpenFolderDialog`/`SDL_ShowOpenFileDialog` + arrastrar y soltar `SDL_EVENT_DROP_FILE`, lista ✓/✗ por pieza con la versión] → Preparar [barra de progreso de `ImportJob`]) y principal con pestañas Jugar (botón Jugar grande, versión detectada, "Ajustes del operador" con `panels::operator_dips`), Controles, Video y sonido, Archivos (estado de `library.json`, "Volver a examinar", "Agregar archivos", "Abrir carpeta de datos" con `SDL_OpenURL`, "Borrar partidas guardadas" con confirmación), Acerca de (versión `KI1_VERSION` de CMake, licencias). Guarda `Settings` al cambiar de pestaña, al Jugar y al salir. Error de `install` → texto con la ruta en el asistente, sin cerrar.
  - Prueba de capturas: `KI_LAUNCHER_SHOT=<base>` dibuja cada pantalla (3 del asistente + 5 pestañas) a `<base>_<nombre>.png` y sale.
- [ ] **Step 1: Pruebas que fallan** en `tests/test_launcher.cpp`:
  - `start_wizard_without_library`: carpeta vacía → `StartScreen::Wizard`.
  - `start_wizard_with_partial_library`: tras instalar solo `kinst.zip` → `Wizard`.
  - `start_main_with_complete_library`: `build/testdata/placa` (o instalada en temporal) → `Main`.
  - `ensure_config_creates_and_keeps`: crea `config/game.ini` igual a la plantilla; si se cambia una línea y se llama de nuevo, el cambio se conserva.
  - `import_job_completes`: `ImportJob` con `KI_TEST_CD` → `finished` true, `Library::complete()`.
  - `import_job_destructor_waits`: crear, `start`, destruir enseguida → no cuelga y `library.json`, si existe, se carga sin error (Review Focus 3).
  - `import_job_unwritable_dir_reports`: destino = un archivo existente (no carpeta) → `finished` true con `err` que contiene la ruta (Review Focus 5).
- [ ] **Step 2: Ver que fallan.**
- [ ] **Step 3: Implementar** `import_job` y `launcher`.
- [ ] **Step 4: Verificar:** `ki_tests` → 0 fallidas; `KI_LAUNCHER_SHOT` produce las 8 capturas y se revisan a ojo (textos enteros, tildes, sin cortes en 960×720).

### Task 6: Launcher ↔ juego en la misma ventana

**Files:**
- Modify: `runtime/main.cpp` (`main()`: sin argumentos → modo launcher; `int run_game(SDL_Window*, SDL_Renderer*, const Options&, const Ini&, std::string* err)`; `Host` acepta ventana/renderer existentes y no los destruye en `shutdown()` si no son suyos; "Salir al launcher" del F10 = `FrameAction::Quit` con marca para volver)
- Modify: `runtime/cpu_interp.cpp`, `runtime/machine.cpp` (lo necesario para que una segunda partida en el mismo proceso empiece desde cero: limpiar `g_tlb_map`/`g_tlb_filled`, `g_codeline1/2`, `g_idle_cache`, `g_code_gen`, estadísticas)

**Interfaces:**
- Consumes: `Launcher` (Task 5), `Settings` (Task 2).
- Produces: opción de prueba `--sessions <n>` (solo con `--headless`): corre la misma partida n veces en el mismo proceso; cada una guarda su `--screenshot` con sufijo `_<i>`.

- [ ] **Step 1: Prueba que falla:** `ki1 --headless --sessions 2 --input-script tests\vs_smoke.txt --frames 2750 --screenshot 2750 <tmp>\s.png` → `s_0.png` y `s_1.png` existen y son idénticas entre sí y a la de smoke (`98106415…`). (Hoy `--sessions` no existe.)
- [ ] **Step 2: Ver que falla.**
- [ ] **Step 3: Implementar** `run_game`, reinicio del estado global y el modo launcher. Si reiniciar el estado global no basta para igualar la captura, *ruling*: el launcher lanza `ki1.exe --data <dir>` como proceso hijo con la ventana oculta y vuelve al terminar (se documenta en el ledger).
- [ ] **Step 4: Verificar:**
  - la prueba de Step 1 pasa; `pipeline.ps1 smoke` y `net` sin cambios;
  - a mano (con `KI_LAUNCHER_AUTOPLAY=1` que pulsa Jugar solo y `--frames`-equivalente `KI_GAME_FRAMES=600`): launcher → juego 600 frames → vuelve al launcher sin cerrar la ventana, en ventana y en pantalla completa;
  - lista para el usuario (Review Focus 2): recorrer asistente y pestañas solo con mando.

### Task 7: Pipeline `ui` y documentación

**Files:**
- Modify: `tools/pipeline.ps1` (`Step-Ui`: `KI_LAUNCHER_SHOT` y `KI_MENU_SHOT` a `saves\ui\`, y `--sessions 2`), `KI1_RECOMP.md` (Fase 6b: hito 2 ✅, uso "abre `ki1.exe`"), `README.md` (cómo empezar: abrir `ki1.exe` y seguir el asistente), `.gitignore` si hace falta.
- [ ] **Step 1:** Añadir `Step-Ui` al `switch` y a la ayuda.
- [ ] **Step 2: Verificar:** `pipeline.ps1 ui` termina OK y deja 8 + 2 capturas; `pipeline.ps1 import`, `smoke`, `net` siguen pasando.
- [ ] **Step 3:** Actualizar documentación.
