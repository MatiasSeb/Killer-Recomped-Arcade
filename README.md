# Killer Instinct (arcade) — recomp para Windows

*English: see [README.en.md](README.en.md). The program itself speaks Spanish and English (it follows Windows, or choose it in **About**).*

Recompilación del **Killer Instinct de arcade (1994)** para Windows. Se juega con teclado o mando, 1 vs 1 en el mismo PC u online con rollback, con el sonido de la placa (DCS) emulado.

> **No incluye el juego.** Necesitas tus propios volcados: el set de MAME `kinst` (`kinst.zip` + `kinst.chd`) o los volcados de tu placa (ROM U98, ROMs de sonido U10–U13 y U33–U36, e imagen del disco duro). Aquí no se dan enlaces.

## Empezar a jugar

1. Descarga el último `KI1Recomp-…-windows-x64.zip` desde **[Releases](https://github.com/MatiasSeb/Killer-Recomped-Arcade/releases)** y descomprímelo en cualquier carpeta.
2. Abre `ki1.exe`. Windows puede mostrar *"Windows protegió su PC"* porque el exe no está firmado: pulsa **Más información → Ejecutar de todas formas**.
3. El asistente te pide dónde están tus archivos. Puedes elegir una carpeta o arrastrar los archivos a la ventana. Cada pieza se reconoce por su contenido, así que da igual cómo se llamen. Se copian una sola vez a `%LOCALAPPDATA%\KI1Recomp` y los originales no se tocan.
4. Revisa los controles y pulsa **Jugar**.

Si quieres llevarlo todo en una sola carpeta (por ejemplo en un pendrive), crea un archivo vacío `portable.txt` junto a `ki1.exe`. Los datos se guardarán en `data\`, al lado del exe.

## Controles por defecto

| Acción | Jugador 1 | Jugador 2 | Mando |
|---|---|---|---|
| Moverse | Flechas | Num 8 / 5 / 4 / 6 | Cruceta o stick |
| Puño rápido / medio / fuerte | Q / W / E | Insert / Inicio / Re Pág | X / Y / RB |
| Patada rápida / media / fuerte | A / S / D | Supr / Fin / Av Pág | A / B / RT |
| Start / Moneda | 1 / 5 | 2 / 6 | Start / Back |

Cada jugador elige en el launcher (pestaña **Controles**, o **F10** en la partida) si juega con **teclado y mando**, **solo teclado** o **solo mando**, y qué mando usa. Por ejemplo: jugador 1 en teclado y jugador 2 con el mando #1. Para cambiar una tecla o botón, haz clic en la acción y pulsa la tecla o el botón nuevo. **Esc**, o mantener un botón del mando 1 segundo, cancela; **Retroceso** la deja libre.

Teclas durante la partida:

| Tecla | Acción |
|---|---|
| F10 | Ajustes |
| F11 | Pantalla completa |
| F12 | Captura de pantalla |
| F5 / F9 | Guardar / cargar la partida en la ranura elegida |
| F7 | Cambiar de ranura (1–10) |
| F3 | Reiniciar |
| F1 | Interruptor de test de la placa |
| Esc | Salir (al launcher si lo abriste desde ahí) |

## Ajustes durante la partida (F10)

- **Video y sonido:** volumen, monitor, pantalla completa, filtro, sincronía vertical, scanlines, **efecto CRT** (curva de tubo, máscara de fósforo y bordes más oscuros; *suave* o *marcado*) y **filtro de sonido** (*como el mueble*, más suave; apagado suena igual que MAME).
- **Controles:** lo mismo que en el launcher.
- **Juego:** sangre, color de la sangre, remates, sonido de la demo, aviso al arrancar, juego libre y tabla de monedas. Se aplican al reiniciar el juego (**Aplicar y reiniciar**).
- **Partidas:** 10 ranuras con miniatura y fecha para guardar y cargar.

Los ajustes se guardan solos al cerrar el menú. Las auditorías y los ajustes que el propio juego escribe en su disco duro se guardan cada medio minuto, así que no se pierden si el PC se apaga.

Si importaste **varias versiones del programa** (U98: L1.5d, L1.4, L1.3, proto 4.7…), elige cuál jugar en **Jugar → Versión del juego**. Solo la L1.5d está probada; las demás se marcan *(sin probar)*. Si juegas una, cuéntanos en GitHub cómo te fue.

## Online

Pestaña **Online** del launcher: uno pulsa **Crear sala** y le pasa el código (por ejemplo `K7Q-M2X`) al otro, que lo escribe y pulsa **Unirse**. No hace falta saber la IP ni abrir puertos. El código dura 10 minutos.

```powershell
.\ki1.exe --room-create            # jugador 1: muestra el código
.\ki1.exe --room-join K7Q-M2X      # jugador 2
```

El **retardo de entrada** es automático (la mitad del ping, mínimo 2 cuadros); se puede fijar en la pestaña Online o con `--delay n`.

Si alguna de las dos redes no deja la conexión directa (pasa con algunas redes de empresa o de datos móviles), queda el modo por IP en **Online → Avanzado**. Ahí el anfitrión necesita el puerto UDP 7845 abierto o redirigido:

```powershell
.\ki1.exe --host            # jugador 1
.\ki1.exe --join 1.2.3.4    # jugador 2
```

Los dos deben usar **la misma versión** del exe y los mismos datos del juego. Si no, la conexión se rechaza y el mensaje dice qué no coincide (con sala, también qué versión tiene el anfitrión). El servidor de salas solo presenta a los dos jugadores; la partida va directa entre los dos PCs ([docs/salas.md](docs/salas.md)).

El launcher avisa cuando hay una versión nueva en Releases. Para eso solo consulta la API pública de GitHub, sin enviar ningún dato tuyo. El aviso se apaga en **Acerca de**.

## Problemas comunes

- **Una pieza dice "falta" en la pestaña Archivos:** te falta esa pieza del juego. Agrega el archivo que la contiene.
- **El juego va lento:** el exe de Releases usa el intérprete (no puede llevar código derivado del juego). Cualquier PC de los últimos 10 años lo mueve a 60 fps. Si no, prueba con la pantalla completa y el efecto CRT apagados.
- **Se ve como una "ola" o un corte horizontal en la imagen:** activa **Sincronía vertical** en *Video y sonido* (viene activada desde la v0.1.1). En pantalla completa (F11) se ve aún mejor, sobre todo con G-Sync o FreeSync.
- **¿Por qué dice 59 fps?** La placa original produce 58,98 imágenes por segundo. Es la velocidad real del juego: a más fps iría más rápido. En un monitor de 120 Hz o más, cada imagen simplemente se muestra varias veces.
- **El mando no responde:** conéctalo antes de abrir el juego y elígelo en **Controles → Mando**.

## Desarrollo

Todo el trabajo técnico (el hardware, cómo funciona la recompilación, los hallazgos y las fases) está en **[KI1_RECOMP.md](KI1_RECOMP.md)**.

Para compilar hace falta CMake, Ninja y clang (llvm-mingw). SDL3 se usa el del toolchain si está, o se compila desde la fuente con `-DKI_FETCH_SDL3=ON`.

```powershell
.\tools\pipeline.ps1 all     # compilar, verificar, capturar jugando, recompilar
.\tools\pipeline.ps1 play
```

El código recompilado (`generated/`) sale de tu propia ROM y nunca se sube al repositorio ni a Releases. El exe oficial se compila con `-DKI_USE_GENERATED=OFF`, con LTO y el perfil de PGO de `pgo/` (`.\tools\pipeline.ps1 pgo` lo regenera). Las versiones se publican al crear una etiqueta `vX.Y.Z` que coincida con la versión de `CMakeLists.txt` ([.github/workflows/build.yml](.github/workflows/build.yml)).

## Licencia

El código de este proyecto es MIT ([LICENSE](LICENSE)). Las bibliotecas de terceros tienen sus propias licencias, en [LICENSES/](LICENSES/). Killer Instinct es una marca de Nintendo; este proyecto no está afiliado a Nintendo ni a Rare.
