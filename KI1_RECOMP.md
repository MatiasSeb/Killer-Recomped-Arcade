# Killer Instinct (arcade, 1994): recompilación estática

Proyecto personal y **no comercial**. Lleva el Killer Instinct de arcade (Rare/Midway, placa
R4600 + disco duro IDE + sonido DCS) a un ejecutable nativo de Windows que se juega con
teclado o mando, en 1vs1 local y online 1vs1 (rollback).

Este documento es la bitácora del desarrollo: qué hay, cómo funciona, qué se descubrió y qué
falta. Se actualiza en cada sesión.

> **Estado al 2026-12-09:** arranca desde tus volcados, llega al título, entra a la selección
> de personajes y juega peleas 1vs1 completas con código recompilado, **con sonido** (placa DCS
> emulada: ADSP-2105 + ROMs de audio). Sin límite corre a ~400 fps con sonido (58,98 fps con el
> ritmo real). Es determinista en imagen y audio, y los savestates incluyen la placa de sonido.
> **Online 1vs1 con rollback** por UDP (`--host` / `--join <ip>`), verificado en local; falta probarlo
> entre dos equipos por internet.

---

## 1. Volcados (NUNCA al repositorio)

Ubicación: `E:\ki arcade\killer instinct\` (carpeta hermana de este repo).

| Pieza | Archivo | Verificación (CRC32 de MAME) |
|---|---|---|
| Programa U98 | `U98 - MAIN CODE\U98-l15d` | `7b65ca3d` = **ki-l15d.u98, v1.5d** ✅ |
| Sonido DCS | `SAMPLES\U10-L1` … `U13-L1`, `U33-L1` … `U36-L1` | las 8 coinciden ✅ |
| Disco duro | `HD IMAGE\ki.img` (formato del emulador Ultra64) | etiqueta "Killer Instinct v1.0 31/10/94", 256.009 sectores |
| Set de MAME | `..\cd\kinst.zip` + `kinst-chd.zip` | ROMs idénticas byte a byte a las de la placa; disco = placa salvo LBA 2-18 (zona de operador) |

Primer paso siempre: `build\ki_tool.exe verify "..\killer instinct"`. Para jugar desde una carpeta de
datos normalizada (también acepta el set de MAME con su `.chd`): `ki_tool import` + `ki1 --data` (Fase 6b).

**Formato `ki.img`:** cabecera de texto de 13 bytes `AG 419 13 47\n` (cilindros, cabezas,
sectores por pista del Seagate ST9150AG) y luego los sectores crudos. El sector 0 es una
etiqueta de texto. `ki_tool extract` lo convierte a `.raw`; el runtime también acepta `.raw`
(por ejemplo de `chdman extracthd` sobre el CHD de MAME). `ki.dat` y `U64KeyMap.dat` son del
emulador Ultra64 y no se usan.

KI2 (`E:\ki arcade\KI2\`) está en la misma placa con el mapa de control reordenado: es la
continuación natural (ver Fase 7).

---

## 2. El hardware (fuente: MAME `src/mame/rare/kinst.cpp`, BSD-3)

| | |
|---|---|
| CPU | IDT R4600 **little-endian**, 100 MHz (50 MHz × 2), caches I/D de 16 KB, MIPS III (64 bits) |
| RAM | 512 KB en 0x00000000 (incluye los dos framebuffers) + 8 MB en 0x08000000 (código y datos) |
| ROM | 512 KB en 0x1FC00000 (arranque, test, cargador del disco) |
| Video | **Sin chip gráfico**: la CPU dibuja todo por software. 320×240, 15 bits BGR555, stride 640 bytes. Base 0x30000 o 0x58000 según el bit 2 del registro de control de video |
| Ritmo | 50 MHz/8 de pixel clock, 406×261 → **58,98 Hz** |
| Disco | ATA/IDE PIO. CS0 en 0x10000100 + n·8, CS1 reg 6 (alt status) en 0x10000170. El juego exige el modelo "ST9150AG" en IDENTIFY |
| IRQ | VBLANK → línea 0 (Cause IP2). IDE → línea 1 (IP3) |
| Sonido | DCS: ADSP-2105 a 10 MHz + 8 ROMs de 512 KB (16 MB entrelazados en bytes pares) |

Registros de control (KI1):

| Dirección | Lectura | Escritura |
|---|---|---|
| 0x10000080 | P1 (activo bajo) | control de VRAM (bit 2 = framebuffer) |
| 0x10000088 | P2 (activo bajo) | reset DCS (bit 0) |
| 0x10000090 | VOLUME (bit 1 = estado DCS, activo alto) | control DCS (flanco 0→1 del bit 1 envía el dato) |
| 0x10000098 | sin uso | dato para la DCS |
| 0x100000A0 | DIP switches | — |
| 0x100000B0 | — | contadores de monedas |

Bits de P1/P2: 0..5 = puño rápido/medio/fuerte, patada rápida/media/fuerte; 6 arriba, 7 abajo,
8 izquierda, 9 derecha, 10 start, 11 moneda. P1 bit 12 = botón de test. DIP: sangre (bits 0-1),
demo sounds (2), fatalities (3), aviso (4), color de sangre (5), monedas (9-13), test (15).

---

## 3. Arquitectura

```
ki1-recomp/
├── KI1_RECOMP.md          este documento
├── CMakeLists.txt         ki_tool, ki_recomp, ki1
├── config/game.example.ini  plantilla de configuración (copiar a game.ini)
├── common/mips.h          decodificador + desensamblador MIPS III compartido
├── tools/ki_tool.cpp      verify / info / extract / disasm / sector / import / diskdiff
├── tools/pipeline.ps1     tubería completa (verify, build, capture, recompile, play, smoke, net, import)
├── recompiler/ki_recomp.cpp  MIPS → C++
├── runtime/
│   ├── ki_cpu.h           estado de la CPU + ABI con el código generado (memoria, TLB, poll)
│   ├── cpu_interp.cpp     intérprete R4600 + despachador híbrido + TLB + salto de bucles ociosos
│   ├── machine.*          placa: bus, registros de control, planificador por línea, savestates, captura
│   ├── ide.* disk.*       ATA PIO + imagen de disco con overlay de escritura
│   ├── dcs.*              placa de sonido DCS: núcleo ADSP-2105 + banco de ROM + latches + DAC
│   ├── config.h           lector .ini
│   ├── netplay.*          online 1vs1: rollback (instantáneas en memoria) + UDP + chequeo de desync
│   ├── content/           volcados sin SDL: huellas, zip, CHD, escáner, carpeta de datos, zona de operador
│   ├── main.cpp           host SDL3: ventana, teclado + mandos, ritmo, hotkeys, grabación de entradas
│   └── rec_empty.cpp      tabla vacía cuando aún no hay código generado
├── generated/             salida de ki_recomp (contiene código del juego: no se sube)
├── capture/               instantánea de RAM + entradas de función (no se sube)
├── saves/                 savestates, overlay del disco, capturas (no se sube)
├── tests/              ki_tests (pruebas de content/) + vs_smoke.txt (guion 1vs1 sin manos)
├── LICENSES/           libchdr (+ LZMA SDK, zstd), miniz, nlohmann/json
```

### Por qué un recomp *híbrido*

El código del juego **no está en la ROM**: la ROM de arranque lo descomprime y lo carga desde el
disco duro a la RAM de 8 MB. Por eso:

1. El runtime arranca con un **intérprete** R4600 completo que corre la ROM real, que a su vez
   lee el disco por IDE emulado.
2. En **modo captura** (`ki1 --interp --capture`) se juega normalmente; el intérprete anota cada
   destino de `jal/jalr` y al salir vuelca RAM + ROM + lista de funciones en `capture/`.
3. `ki_recomp` lee esa instantánea, descubre más funciones siguiendo los `jal` estáticos (punto
   fijo), y emite C++.
4. Al recompilar, el juego corre con el código nativo. Cada función recompilada guarda una copia
   de las instrucciones originales; antes de usarla se compara con la RAM (y se vuelve a comparar
   si se escribe en una línea de 64 bytes que contenga código). Si no coincide, se interpreta. El
   intérprete es la red de seguridad para todo lo que no se capturó.

### Reglas que comparten intérprete y recompilado

- 1 ciclo por instrucción. El recompilado cobra el bloque entero al entrar y devuelve 1 ciclo
  cuando un branch-likely anula su delay slot.
- Eventos (líneas de video, IDE, timer de Count/Compare) e interrupciones **solo** en puntos de
  poll: entrada de función y saltos tomados hacia atrás.
- Las interrupciones desde código recompilado se sirven *anidadas*: se entra al vector, se
  ejecuta hasta `eret` y se vuelve al mismo punto. Si el handler cambia de contexto (EPC distinto),
  se lanza `KiRedirect` y el bucle principal sigue interpretando desde el nuevo PC.
- `jr ra` retorna; `j` a otra función es salto de cola; `jr` calculado usa tablas de `switch`
  detectadas o, si no hay, un `switch` sobre todas las direcciones de la función.

### Tiempo y video

`Machine::run_events` avanza por líneas de 6.496 ciclos (261 líneas). En la línea 240 levanta
VBLANK, copia el framebuffer y llama al host, que presenta, lee entradas y espera hasta completar
1/58,98 s.

### Sonido (placa DCS)

`dcs.cpp` emula la placa a bajo nivel (LLE), con la semántica de MAME (`adsp2100` + `dcs.cpp`):

- **Núcleo ADSP-2105** a 10 MHz: ALU, MAC de 40 bits, shifter, dos DAGs con buffers circulares y
  bit-reverse, pilas de PC/contador/estado/bucle, `DO UNTIL` por hardware, bancos de registros,
  IRQ0/1/2 + timer, `IDLE`.
- **Placa 2K**: 1 K de RAM interna de programa (boot desde la ROM), 2 K de SRAM externa
  compartida programa/datos (los datos ven los 16 bits altos de cada palabra de 24), ventana de
  ROM de 4 K palabras por banco (0x2000), selector de banco (0x3000), latch con la CPU principal
  (0x3400, auto-ack), registros de control (0x3FE0).
- **Audio**: el SPORT1 en autobuffer apunta a un buffer circular en la memoria de datos; cada
  medio buffer la placa lo copia al DAC e interrumpe por IRQ1 al dar la vuelta. 31.250 Hz (reloj
  externo), mono 16 bits.
- **Tiempo**: la DCS lleva su contador de ciclos y la máquina la adelanta hasta `ciclos_CPU / 10`
  antes de cada acceso de E/S a la placa (0x88, 0x90) y al final de cada línea. Todo el estado va
  en los savestates (formato v2).
- **Bucles de espera del ADSP**: el programa de sonido gira esperando que el autobuffer mueva I7
  (`AR = I7; AF = AR - AY0; if GE jump`). Si un bucle corto sin memoria ni pilas deja el estado
  idéntico en dos pasadas seguidas, se salta hasta el próximo evento. Exacto (audio bit a bit
  igual) y pasa de ~110 a ~400 fps.
- **Salida**: `main.cpp` vacía las muestras en cada VBLANK hacia un `SDL_AudioStream` (SDL
  remuestrea al dispositivo) y ajusta levemente la velocidad para mantener `latency_ms` en cola.
  En avance rápido el audio se descarta.

---

## 4. Uso

```powershell
.\tools\pipeline.ps1 build        # compila con el toolchain RetComM (clang + SDL3 estático)
.\tools\pipeline.ps1 verify       # comprueba tus volcados
.\tools\pipeline.ps1 capture      # juega con el intérprete; cada sesión suma funciones
.\tools\pipeline.ps1 recompile    # genera C++ y recompila
.\tools\pipeline.ps1 play         # a jugar
.\tools\pipeline.ps1 smoke        # prueba 1vs1 sin manos + chequeo de determinismo
.\tools\pipeline.ps1 net          # online: rollback forzado + dos procesos por UDP (también con discos distintos)
.\tools\pipeline.ps1 import       # importa los volcados a build\testdata y corre ki_tests
```

Opciones de `ki1.exe`: `--data carpeta`, `--interp`, `--capture`, `--headless`, `--frames N`,
`--screenshot N archivo.png`, `--load estado`, `--save-at N estado`, `--record f`, `--replay f`,
`--input-script f`, `--wav archivo.wav` (vuelca el audio, también sin ventana).
Online: `--room-create`, `--room-join código`, `--room-server url`, `--host [puerto]`,
`--join ip[:puerto]`, `--delay n|auto`, `--rollback-test [n]`, `--net-lag ms`, `--net-loss pct`
(ver Fase 6 y el hito 3 de la Fase 6b).
Variables de depuración: `KI_OPSTATS=desde:hasta` (histograma de opcodes y PCs interpretados),
`KI_IDE_DELAY=ciclos`, `KI_DCSLOG=1` (comandos enviados a la placa de sonido), `KI_DCSPROF=1`
(perfil de PCs del ADSP + volcado de su RAM de programa), `KI_MENU_SHOT=frame:base` (captura la
ventana con el menú abierto en ese frame: `base_main.png`, `base_ctrl.png`, `base_game.png`).

Audio en `game.ini`: `[audio] enabled`, `volume` (0-400 %), `latency_ms`.

### Controles por defecto (todo configurable en `game.ini`)

| | Jugador 1 | Jugador 2 | Mando (cada jugador) |
|---|---|---|---|
| Mover | W A S D | Flechas | D-pad / stick izquierdo |
| Puño rápido / medio / fuerte | U I O | Num 4 5 6 | X / Y / RB |
| Patada rápida / media / fuerte | J K L | Num 1 2 3 | A / B / RT |
| Start / moneda | 1 / 5 | 2 / 6 | Start / Back |

Primer mando conectado = J1, segundo = J2 (`[pad] p1_index / p2_index`). Izquierda+derecha a la
vez se anula (SOCD neutro).

Hotkeys: **F1** test switch (menú de servicio), **F2** botón de test, **F3** reset, **F5** guardar
estado, **F7** cambiar slot, **F9** cargar estado, **F8** volcar captura, **F11** pantalla
completa, **F12** captura PNG, **P** pausa, **Tab** avance rápido, **Esc** salir,
**F10** (o el botón Guide del mando) menú de ajustes: volumen, pantalla completa, filtro, escalado
entero, scanlines, remapeo de teclado y mando por jugador, qué mando usa cada uno, reinicio y
"Guardar en game.ini" (sólo cambia esos valores y respeta los comentarios del archivo). En red sólo
funcionan Esc, F11 y F12.

Por defecto: **Free Play**, sangre roja alta, fatalities activados.

---

## 5. Fases

### Fase 0: base ✅
- [x] Verificación de volcados contra los CRC de MAME (`ki_tool verify`)
- [x] Lector de la imagen `AG` de Ultra64 y de `.raw`; overlay de escritura para no tocar tu imagen
- [x] Build con el toolchain RetComM (clang 22, SDL3 estático), sin dependencias extra

### Fase 1: la placa en el intérprete ✅
- [x] R4600: MIPS III entero de 64 bits, LWL/LWR/LDL/LDR/SWL/SWR/SDL/SDR little-endian, LL/SC,
      mult/div de 32 y 64 bits, COP0 (Status, Cause, EPC, Count/Compare, ERET), COP1 completo
      (S/D/W/L, FR=0/1, comparaciones, redondeos)
- [x] **TLB real** de 48 entradas (kuseg/kseg2), con mapa de páginas de 4 KB
- [x] Saltos dentro de delay slots con la semántica de MAME
- [x] IDE ATA PIO (IDENTIFY con "ST9150AG", READ/WRITE SECTORS y MULTIPLE, SET MULTIPLE, INIT
      DEVICE PARAMETERS, CHS y LBA, IRQ, SRST)
- [x] Registros de control, DIP switches, framebuffer doble, VBLANK, ritmo de 58,98 Hz
- [x] Arranca, pasa los tests de la ROM, carga el juego del disco, llega al título y al modo attract

### Fase 2: recompilador ✅ (primera versión)
- [x] Captura de funciones + instantánea de RAM
- [x] Descubrimiento por punto fijo, tablas de `switch`, `jr` calculados, saltos de cola
- [x] Validación del código en tiempo de ejecución (copia de instrucciones + líneas de 64 B)
- [x] Salto exacto de bucles ociosos (espera de VBLANK): de 85 a ~500 fps en pelea
- [x] Prueba 1vs1 sin manos (`tests/vs_smoke.txt`): selección, pelea Jago vs Fulgore
- [ ] Más cobertura: capturar jugando todos los personajes, escenarios, combos, ultras, finishers,
      high scores y el menú de test. Mirar el contador `interp` del título de la ventana
- [x] ~~Emitir directamente los saltos dentro de delay slot~~ y ~~llamadas directas entre funciones
      conocidas~~: probados y descartados (10/12/2026). Se implementaron los dos (los 2 casos "bne x;
      beq x" con la semántica de MAME, y los 2249 `jal` fijos como llamada directa validada) y se
      midió la pelea del smoke de 2750 cuadros: ~6,0 s con y sin llamadas directas, dentro del
      ruido; el tiempo no está en `ki_call`. Los saltos en delay slot, además, cambian la partida
      del smoke (el resto de esas 2 funciones deja de correr en el intérprete y cambia el momento
      de las interrupciones; ver el desfase de timing más abajo). Sin ganancia y con más código, se
      quedan delegados al intérprete. El exe de Releases no lleva código generado, así que no le
      afectaba en ningún caso

### Fase 3: sonido DCS ✅
- [x] Núcleo ADSP-2105 (ALU, MAC, shifter, DAG, bucles por hardware, pilas, IRQ, timer, IDLE)
- [x] Placa DCS 2K: boot desde ROM, banco de ROM, SRAM compartida, latches con auto-ack,
      autobuffer SPORT1 → DAC, reboot por SYSCONTROL, reset desde la CPU principal (0x88)
- [x] Bit de estado real (VOLUME bit 1 = latch de entrada vacío, `control_r` bit 11)
- [x] Salida SDL3 (`SDL_AudioStream`) con control de latencia; `--wav` para pruebas
- [x] Savestates con la placa de sonido (formato v2); `--save-at` + `--load` reproducen imagen y
      audio idénticos byte a byte
- [x] Salto exacto de bucles de espera del ADSP (~110 → ~400 fps sin límite)
- [x] `pipeline.ps1 smoke` comprueba también que haya audio y que sea idéntico entre corridas
- [x] Comparado con MAME (`src/mame/shared/dcs.cpp`, `dcs_audio_2k`): misma frecuencia de SPORT1
      (reloj interno `2*(SCLKDIV+1)*16` ciclos o externo 31,25 kHz), misma copia del autobuffer,
      mono 16 bits, ganancia 1.0 y sin filtro. Falta solo escucharlo contra una placa real.
- [x] Filtro opcional "como el mueble": paso bajo Butterworth de 2.º orden a 9 kHz (`audio.filter`).
      Apagado por defecto (= MAME); solo se aplica a lo que suena, el `--wav` sigue crudo

### Fase 4: calidad de juego (en curso)
- [x] Menú en pantalla propio (F10 / Guide), dibujado con la fuente 8x8 de SDL3 sobre el juego
      pausado: audio, video, mandos, reinicio
- [x] Remapeo de teclado y mando desde el juego, por jugador (tecla o botón o gatillo; el mando
      con el que asignas pasa a ser el de ese jugador), "restaurar por defecto"
- [x] Guardar ajustes en `game.ini` sin perder comentarios ni formato (`Ini::update_file`)
- [x] Filtros: escalado entero, bilinear, scanlines suaves/fuertes (`[video] scanlines`)
- [x] DIPs desde el menú: pestaña **Juego** del F10 (sangre, color, remates, demo, aviso, juego
      libre y las 17 tablas de monedas de MAME); se aplican con "Aplicar y reiniciar" (o F3)
- [x] Ranuras de savestate con miniatura: pestaña **Partidas** (10 ranuras, PNG + fecha); F5/F7/F9
      muestran un aviso en pantalla
- [x] Efecto CRT sin shaders (`video.crt` 0/1/2): textura intermedia a múltiplo entero con
      scanlines y máscara de apertura (3 px RGB, mezcla MOD), pegada a la ventana con una malla
      curvada de 32x24 (`SDL_RenderGeometry`) que lleva el oscurecido de los bordes; el brillo
      perdido se devuelve con `SDL_SetRenderColorScale`
- [x] Guardado automático: los ajustes al cerrar el F10 y al salir (solo las claves cambiadas en el
      juego: lo editado a mano en game.ini mientras corre no se pisa);
      el overlay del disco (auditorías, ajustes del operador) cada ~30 s, con escritura atómica
- [ ] Desfase de timing entre intérprete y recompilado: es por diseño (el recompilado cobra los
      ciclos por bloque y el intérprete por instrucción). Cada uno es determinista; solo impide
      compartir repeticiones entre el exe oficial y un build local con código generado

### Fase 5: rendimiento y empaquetado
- [x] LTO (`KI_LTO`, activado) y PGO con perfil en el repo (`pgo/ki1.profdata`, se regenera con
      `pipeline.ps1 pgo`: pelea del smoke + attract + prueba de rollback, sin código generado).
      Exe oficial (solo intérprete), pelea del smoke de 2750 cuadros: ~170 fps → ~250-270 fps.
      Imagen y audio idénticos (`b815a970…` / `f881f198…`)
- [ ] Release sin volcados ni código generado: el usuario apunta a sus archivos y la primera
      ejecución hace captura + recompilación (como el plan de la colección Syphon Filter)

### Fase 6: online 1vs1 ✅ (base funcionando; falta probarlo entre dos casas)
`netplay.cpp`: rollback estilo GGPO sobre UDP, sin dependencias externas.

```powershell
.\build\ki1.exe --host            # jugador 1 (abre el puerto UDP 7845 en el router)
.\build\ki1.exe --join 1.2.3.4    # jugador 2
```

- [x] **Instantáneas en memoria** cada frame (`Machine::snapshot/restore`: CPU, RAM, IDE, DCS,
      registros, overlay del disco por generación), anillo de 16
- [x] **Rollback**: la entrada remota que falta se predice repitiendo la última; al llegar la real
      y no coincidir se restaura el frame y se re-simula hasta el presente sin imagen ni sonido
- [x] Todos los frames en red se reanudan por el mismo camino (`FrameAction::Redirect` tras el
      VBLANK), así un frame re-simulado se ejecuta exactamente igual que uno normal
- [x] **UDP** propio: saludo con la huella de ROM + disco + ROMs de sonido + build recompilado
      (builds distintos se rechazan); el anfitrión impone DIPs y retardo; las entradas viajan
      redundantes (hasta 64 frames sin confirmar por paquete) con acuse, así tolera pérdidas
- [x] Retardo de entrada configurable (`--delay`, `[net] delay`, 0-8) y rollback hasta
      `max_rollback` (luego espera al rival); frena un poco al que va adelantado
- [x] **Desincronización**: hash de RAM + CPU + DCS de cada frame 60 confirmado, intercambiado; si
      difiere se avisa en el título y en la consola
- [x] En red ambos arrancan del disco original sin overlay (las auditorías/ajustes locales harían
      que cada lado leyera datos distintos) y se desactivan los savestates, reset y pausa
- [x] Sonido: las muestras de los frames re-simulados se descartan
- [x] Pruebas: `--rollback-test [n]` (local, retrocede n frames cada 7), `--net-lag`,
      `--net-loss`, y `pipeline.ps1 net`: el rollback forzado (391 rollbacks) y dos procesos por UDP
      con 50 ms y 5 % de pérdida terminan **idénticos** a la partida local (imagen y hashes)
- [ ] Probar entre dos equipos reales por internet y ajustar retardo/pacing
- [ ] Coste: re-simular va a ~230-400 fps, así que un rollback de 8 frames tarda ~30 ms (casi dos
      frames). Para conexiones malas: subir el retardo; mejora futura: instantáneas por páginas
      sucias y omitir el dibujo en los frames re-simulados
- [ ] Emparejamiento: hoy IP directa; luego código de sala / relay / perforación de NAT
- [ ] Menú en pantalla para conectar (hoy por línea de comandos)

### Fase 6b: launcher y distribución (en curso)
Diseño: [docs/superpowers/specs/2026-12-09-launcher-design.md](docs/superpowers/specs/2026-12-09-launcher-design.md).
Un solo `ki1.exe` con launcher Dear ImGui, archivos por contenido, online por código de sala y
versiones en GitHub Releases. Cinco hitos:

**Hito 1: archivos ✅** (plan: `docs/superpowers/plans/2026-12-09-launcher-hito1-archivos.md`)
- [x] `runtime/content/`: CRC32/SHA1, tabla de piezas de MAME (todas las revisiones del programa;
      solo L1.5d marcada como probada), lectores de **zip** (miniz) y **CHD v5** (libchdr, verifica
      el SHA1 que trae el propio CHD)
- [x] Escáner por **contenido**: carpetas, zips, CHD sueltos o dentro de un zip, `.img` de Ultra64 y
      `.raw`; nombres cambiados, rutas con tildes/ñ, duplicados, faltantes y archivos dañados
- [x] Carpeta de datos (`ki_tool import`): `roms/`, `disk/ki.raw`, `disk/ki.ovl`, `saves/`,
      `library.json`; escritura atómica, importación parcial que se completa después, el overlay se
      conserva al reimportar y se respalda (`ki.ovl.bak`) si cambia el disco; modo portátil con
      `portable.txt` junto al exe (si no, `%LOCALAPPDATA%\KI1Recomp`)
- [x] `ki1 --data <carpeta>` juega desde la carpeta de datos
- [x] Placa real vs MAME: solo difiere la **zona de operador (LBA 2-18)** → la huella online la
      excluye y el anfitrión se la envía al invitado (protocolo de red v2). `pipeline.ps1 net`
      prueba anfitrión con disco de placa e invitado con el de MAME: idénticos a la partida local
- [x] `ki_tests` (29 pruebas) y `pipeline.ps1 import`

```powershell
.\build\ki_tool.exe import "..\cd" "..\killer instinct" --data "$env:LOCALAPPDATA\KI1Recomp"
.\build\ki1.exe --data "$env:LOCALAPPDATA\KI1Recomp"
.\build\ki_tool.exe diskdiff <disco_a> <disco_b>     # img, raw, chd o carpeta de datos
```

**Hito 2: launcher ✅** (plan: `docs/superpowers/plans/2026-12-09-launcher-hito2-launcher.md`)
- [x] Abrir `ki1.exe` sin argumentos abre el **launcher** (Dear ImGui 1.92, fuente Roboto incluida,
      tema con los colores del F10 original en `runtime/ui/theme.h`, textos en `runtime/ui/strings.h`).
      Con cualquier argumento se comporta como antes (`--host`, `--join`, `--data`, pruebas…)
- [x] Asistente de primera vez: bienvenida → tus archivos (elegir carpeta/archivos o arrastrar a la
      ventana; lista de piezas listo/falta con la versión) → preparar (importación en segundo plano
      con barra de progreso)
- [x] Pestañas **Jugar** (versión, disco, ajustes del operador = DIP), **Controles** (con prueba en vivo), **Video y
      sonido** (con monitor), **Archivos** (carpeta de datos, agregar piezas, borrar partidas) y **Acerca de**
      (versión y licencias). Ratón, teclado y mando. Los ajustes van a `<datos>/config/game.ini`
- [x] **Jugar** corre la partida en la misma ventana; Esc o "Salir al launcher" (F10) vuelven
- [x] Menú **F10** rehecho en ImGui con los mismos paneles (`runtime/ui/panels.cpp`); `Settings`
      (`runtime/settings.cpp`) reúne ajustes, DIP, captura de botones y guardado en `game.ini`
      (solo reescribe lo que cambió)
- [x] Rutas Unicode en todo el juego (`fopen_u`, argumentos en UTF-8)
- [x] `ki_tests` (54 pruebas) y `pipeline.ps1 ui` (capturas de cada pantalla, ida y vuelta,
      dos partidas seguidas en un proceso idénticas a `smoke`)

```powershell
.\build\ki1.exe                                    # launcher (datos en %LOCALAPPDATA%\KI1Recomp)
.\build\ki1.exe --launcher --data <carpeta>         # launcher con otra carpeta de datos
.\tools\pipeline.ps1 ui
```

**Hito 4: publicación ✅** (plan: `docs/superpowers/plans/2026-12-10-launcher-hito4-publicacion.md`;
hecho antes que el 3 porque la prueba online entre dos casas necesita el mismo exe en ambas)

- Repositorio: https://github.com/MatiasSeb/Killer-Recomped-Arcade (MIT; nunca volcados, disco,
  `generated/` ni capturas, ver `.gitignore`).
- `.github/workflows/build.yml`: en cada push compila con llvm-mingw `20260616` (el mismo clang
  22.1.8 del desarrollo), SDL 3.4.10 desde la fuente (`-DKI_FETCH_SDL3=ON`) y **sin código
  generado** (`-DKI_USE_GENERATED=OFF`), corre `ki_tests` (sin volcados: 33 ok, 28 saltadas) y
  arma `KI1Recomp-<versión>-windows-x64.zip` (+ `.sha256`). En una etiqueta `v<versión>` (debe
  coincidir con `project(VERSION)`) crea la Release.
- El exe oficial solo usa DLL de Windows (UCRT incluido desde Windows 10). Pesa 7,4 MB.
- Acerca de muestra versión, commit y protocolo online; botón a la página del proyecto.
- Aviso de actualización: WinHTTP a `api.github.com/repos/<repo>/releases/latest` en un hilo
  (User-Agent `KI1Recomp`, 5 s, máx. 1 MB, solo enlaces `https://github.com/`), nunca descarga
  nada. Se apaga con `[launcher] check_updates = 0` o la casilla de Acerca de. Pruebas:
  `compare_versions`, `is_newer`, `parse_latest_release`; `KI_UPDATE_FAKE=v0.2.0` para la captura.
- **Intérprete vs recompilado no dan la misma imagen** en el smoke (frame 2750): el recompilado
  cobra los ciclos por bloque al entrar y el intérprete por instrucción, así que los eventos caen
  en otros puntos. Ambos son deterministas por separado. Consecuencia para el online: solo juegan
  juntos exe idénticos; el oficial de Releases es la referencia. La huella online es
  `net_build_id(contenido, versión, commit)`: ROM + disco + funciones recompiladas + versión y
  commit del exe, así que dos versiones distintas se rechazan con un mensaje claro. El exe oficial da `b815a970…` (PNG) / `f881f198…` (WAV), igual que
  `build\ki1.exe --interp`.

**Controles nuevos (antes de v0.1.0):** J1 flechas + Q W E (puños) / A S D (patadas); J2 numérico
8 5 4 6 + Insert/Inicio/RePág (puños) / Supr/Fin/AvPág (patadas). Cada jugador elige
`[input.pN] device = both | keyboard | pad` (launcher: "Juega con"). La plantilla ya no fija
teclas (comentadas), así los valores por defecto salen del código. Retroceso deja libre una
acción; Supr ahora es asignable.

**v0.1.1: retraso de entrada y ritmo de imagen.** Medido con `KI_FRAMESTATS=1` (al salir imprime
emulación, tiempo entre imágenes, edad de la entrada y cuadros que no alcanzaron):

| | v0.1.0 | v0.1.1 |
|---|---|---|
| Edad de la entrada (pulsación → cuadro que la usa), mediana | 16,9 ms | 2,1 ms |
| Entre imágenes, p1–p99 (ideal 16,95) | 14,6–19,5 ms | 16,2–17,6 ms |

- Antes: leer entrada → presentar → dormir hasta el cuadro siguiente → emular. La entrada
  envejecía durante la espera y la imagen salía cuando terminaba la emulación (variable).
- Ahora: dormir → presentar → leer entrada (con `SDL_PumpEvents`) → emular. El online igual
  (espera antes de muestrear la entrada local; tras un rollback no se espera de nuevo).
- vsync activado por defecto (`video.vsync = 1`, casilla "Sincronía vertical" en Video y sonido y
  F10). Con vsync apagado se ve tearing (la "ola" al desplazarse el fondo). Medido: sin costo de
  latencia en un monitor de alta frecuencia.
- Los cuadros que tardan más de 16,95 ms en emularse están solo en el arranque (primeros ~50).

**Lote v0.2 (antes del online) ✅:** inglés (tabla de textos ES/EN, `launcher.language` =
auto/es/en; "auto" sigue a Windows), DIPs y ranuras en el F10, guardado automático, efecto CRT,
filtro de sonido, varias versiones del programa en la carpeta de datos
(`roms/programs/<crc>.bin`, combo "Versión del juego"; las no probadas lo dicen), LTO + PGO.
Las otras revisiones (L1.4, L1.3, proto 4.7, AnyIDE) usan el mismo disco y la misma placa en
MAME; quedan sin probar porque no tenemos esos volcados. La firma del exe se descartó (costo).

- [ ] Hito 3: online con código de sala (Cloudflare + STUN + perforación de NAT). Código listo en
  dos PRs; servidor desplegado en `https://ki1-salas.matiasbustoslagos.workers.dev` (15/12/2026,
  probado con dos exes en este PC: sala, conexión y partida idénticas). Falta probarlo entre dos casas.
  - `server/`: Worker + Durable Object (una sala por código, borra a los 10 min, límite de
    creación por IP). Protocolo y despliegue en `docs/salas.md`.
  - `runtime/net/`: `udp` (socket común, también lo usa `netplay`), `stun` (RFC 5389, por el mismo
    socket del juego), `http` (WinHTTP), `rooms` (`room_connect`: STUN → crear/unirse → esperar
    al rival → perforación de NAT a su IP pública y a la de su casa a la vez). Después sigue el
    saludo de siempre por ese socket. Paquetes de perforación con magic `KI1P` y nonce del código.
  - Protocolo online 3. Retardo `auto` = ceil(ping / 2 / 16,95 ms), entre 2 y 8, lo fija el
    anfitrión con el ping medido en la perforación (por IP, auto = 2).
  - URL del servidor: `-DKI1_ROOM_SERVER=...` al compilar, `[net] room_server` o `--room-server`.
  - Pruebas: `ki_tests` (`test_net.cpp`: perforación por localhost y `room_connect` con un servidor
    falso) y `npm test` en `server/` (CI: job `servidor`).
- [ ] Hito 5: relay, probar otras revisiones (con volcados de quien las tenga)

### Fase 7: Killer Instinct 2
- [ ] Mapa de control reordenado de kinst2 (ya documentado en MAME) y offset 11 del modelo de disco
- [ ] Verificar volcados de `E:\ki arcade\KI2\` y repetir captura + recompilación

---

## 6. Hallazgos (bitácora técnica)

- **2026-12-08 · Salto dentro de delay slot.** El descompresor de la ROM (0x9FC00E34) usa
  `bne a1,zero,X` con un `beq a1,zero,X` en su delay slot. Se implementó la semántica de MAME:
  si el primer salto se tomó, el segundo se calcula relativo al destino del primero. El
  recompilador delega esas funciones al intérprete.
- **2026-12-08 · La paleta de los luchadores va por la TLB.** El dibujante de sprites
  (0x88011094) hace `lbu idx` seguido de `lh color, 0(idx)`: lee la paleta en la dirección
  *virtual* 0x000-0x0FF, que el juego mapea con la TLB a la paleta del personaje que está
  dibujando. Con traducción identidad los luchadores salían negros con puntos azules y verdes.
  Solución: TLB real con mapa de páginas en `ki_pa()`.
- **2026-12-08 · Espera de VBLANK.** El juego termina su frame y gira en `mfc0 v1,Cause;
  andi 0x400; beq` contando vueltas en `a0`. Se salta exactamente (`idle_skip`).
- **2026-12-08 · Duff's device.** Los bucles de dibujo saltan con `jr` calculado al medio de
  código desenrollado. El recompilador emite un `switch` sobre todas las direcciones.
- Comandos DCS al arrancar: `55 aa aa 55 55 aa a9 56 00 ...` (pruebas del protocolo de la placa).
- **2026-12-09 · Placa de sonido.** El juego manda los comandos en pares de bytes (`0005 0064`,
  `0008 00a8`...). En el attract casi no hay sonido (sólo un tono de prueba al arrancar y la voz del
  título hacia el segundo 23), con o sin "demo sounds"; en selección y pelea, música y efectos
  continuos (~360 comandos en el 1vs1 de prueba). La placa nunca deja el latch lleno: el ADSP lo
  lee enseguida por IRQ2.
- **2026-12-09 · El ADSP no usa IDLE.** El 73 % del tiempo giraba en dos bucles que esperan que el
  autobuffer mueva I7 (0x130-0x132 y 0x136-0x138). Se resolvió con la detección de punto fijo de
  bucles puros (ver "Sonido"), comprobada comparando el WAV antes y después.
- En MAME la región `dcs` es `ROMREGION_ERASEFF`: el byte alto de cada palabra de ROM vale 0xFF.
  El reset de la placa (`0x88` bit 0) es activo bajo: 0 = detenida.
- El juego escribe 0x00000001 en 0x10000000 al arrancar (sin mapear en MAME; se ignora).
- Instrucciones `cache` usadas: Index Writeback Invalidate D (op 1). No-op correcto porque la
  memoria emulada es coherente.
- **2026-12-09 · Disco de placa real vs `kinst.chd` de MAME.** Mismo tamaño (256 009 sectores) y
  solo **13 sectores distintos**, todos en LBA 2-18 (`ki_tool diskdiff`). LBA 0 es la etiqueta, LBA 1
  es igual en ambos, y desde LBA 19 empiezan los datos del juego (comprimidos), idénticos. En una
  partida el juego escribe justo en esa zona (overlay: LBA 2-4 y 12-18): son auditorías, récords y
  ajustes del operador. Con el mismo guion, la partida sale distinta según el disco (la imagen y el
  audio del cuadro 2750 cambian), así que en red ambos lados deben arrancar con la misma zona 2-18.

---

## 7. Decisiones (y por qué)

1. **Recomp híbrido con intérprete de respaldo**, no estático puro: el código vive en el disco y
   se carga en RAM, puede haber rutas no capturadas, y así el juego siempre corre.
2. **Todo en C++ y CMake con el toolchain RetComM** (el mismo de la colección Syphon Filter): sin
   Python ni dependencias nuevas.
3. **Nunca modificar los volcados**: lo que el juego escribe en el disco va a `saves/ki1_disk.ovl`.
4. **El framebuffer se presenta tal cual** (320×240 BGR555): la placa no tiene GPU, así que no hay
   nada que "mejorar" sin tocar el dibujado del juego.
. **Huella online sin la zona de operador (LBA 2-18)** y el anfitrión le envía esa zona al
   invitado al conectar: así juegan juntos discos legítimos distintos (placa real, MAME) y la
   simulación es idéntica. Cualquier diferencia fuera de esa zona es otra revisión del disco y se
   rechaza.

## 8. Licencias y límites

Proyecto no comercial para uso con volcados propios. No se distribuyen ROMs, imagen de disco ni
código generado (contiene el código del juego). La información de hardware viene del driver de
MAME (BSD-3, Aaron Giles y Bryan McPhail). La CPU, la placa y el recompilador son código propio;
la excepción es `runtime/dcs.cpp`, cuyo núcleo ADSP-2105 y placa DCS siguen de cerca el código de
MAME (`src/devices/cpu/adsp2100`, `src/mame/shared/dcs.cpp`, BSD-3-Clause, copyright Aaron
Giles): si se redistribuye el fuente hay que conservar ese aviso y el texto de la licencia BSD-3.
