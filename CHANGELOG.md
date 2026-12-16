# Cambios / Changelog

Cada versión tiene su sección `## vX.Y.Z`. Al publicar una etiqueta, el texto de esa sección se usa como notas de la Release (`tools/release-notes.ps1`). Sin sección, la Release no se publica.

Each version has its own `## vX.Y.Z` section, used as the Release notes when the tag is published.

## v0.3.2 — 2026-12-15

### Corregido
- El servidor de salas vuelve a su dirección de la v0.3.0. El online con código de sala de la v0.3.1 deja de funcionar: actualiza a esta (la v0.3.0 vuelve a funcionar).

### Fixed (English)
- The room server is back at its v0.3.0 address. Room-code online in v0.3.1 stops working: update to this one (v0.3.0 works again).

## v0.3.1 — 2026-12-15

### Corregido
- El online con código de sala de la v0.3.0 apuntaba a una dirección del servidor que ya no existe: esta versión usa la nueva. Si tienes la v0.3.0, actualiza a esta.

### Fixed (English)
- Room-code online in v0.3.0 pointed to a server address that no longer exists; this version uses the new one. If you have v0.3.0, update to this one.

## v0.3.0 — 2026-12-15

### Añadido
- **Online con código de sala.** Pestaña **Online** del launcher: uno crea la sala y le pasa el código de 6 letras al otro. Sin IP ni puertos abiertos. El modo por IP sigue en **Online → Avanzado**.
- **Retardo de entrada automático** según el ping (se puede fijar a mano).
- Si las versiones no coinciden, el mensaje dice qué versión tiene el anfitrión.

### Cambiado
- El protocolo online pasa a la versión 3: no se conecta con la v0.2.0.

### Corregido
- Si editas `game.ini` a mano con el juego abierto, al salir ya no se pierden tus cambios: solo se guarda lo que cambiaste dentro del juego.

### Added (English)
- **Online with a room code.** Launcher **Online** tab: one player creates the room and gives the 6-letter code to the other. No IPs or port forwarding. IP mode is still under **Online → Advanced**.
- **Automatic input delay** from the ping (can be set by hand).
- If versions don't match, the message says which version the host has.

### Changed (English)
- Online protocol is now version 3: it does not connect with v0.2.0.

### Fixed (English)
- Editing `game.ini` by hand while the game is running no longer gets overwritten on exit: only what you changed in-game is saved.

## v0.2.0 — 2026-12-10

### Añadido
- **Inglés.** El launcher, el menú F10 y los mensajes están en español e inglés. Por defecto sigue el idioma de Windows; se cambia en **Acerca de**.
- **F10 → Juego:** sangre, color de la sangre, remates, sonido de la demo, aviso al arrancar, juego libre y las 17 tablas de monedas. Se aplican con **Aplicar y reiniciar**.
- **F10 → Partidas:** 10 ranuras con miniatura y fecha. F5, F7 y F9 muestran un aviso en pantalla.
- **Efecto CRT** (*suave* o *marcado*): curva de tubo, máscara de fósforo, scanlines y bordes más oscuros.
- **Filtro de sonido "como el mueble"** (opcional): suaviza los agudos. Apagado, el sonido es igual al de MAME.
- **Varias versiones del juego:** si importas más de una ROM de programa (L1.5d, L1.4, L1.3, proto 4.7…), eliges cuál jugar en **Jugar → Versión del juego**. Solo la L1.5d está probada; las demás se marcan *(sin probar)*.
- README en inglés (`README.en.md`, también dentro del zip).

### Cambiado
- **Más rápido:** el exe oficial va un ~50 % más rápido (de ~170 a ~250 fps sin límite de velocidad), así que pide menos al PC.
- **Los ajustes se guardan solos** al cerrar el F10 y al salir. Ya no hay botón Guardar.
- Las auditorías y los ajustes de operador del juego se guardan cada medio minuto, así que no se pierden si el PC se apaga de golpe.

### Corregido
- Una partida guardada a medias (disco lleno, corte de luz) ya no estropea la partida anterior de esa ranura, y cargarla ya no deja el juego en mal estado.
- Cambiar de versión del juego durante una importación podía dejar los archivos desincronizados.

### Added (English)
- English for the launcher, F10 menu and messages (follows Windows; change it in **About**).
- F10 → **Game**: blood, finishing moves, demo sounds, free play and the 17 coinage tables (**Apply and restart**).
- F10 → **Save states**: 10 slots with thumbnail and date.
- **CRT effect** (subtle / strong) and an optional **cabinet-style sound filter** (off = same as MAME).
- Choose between several imported **program versions** in **Play → Game version** (only L1.5d is tested).
- `README.en.md`.

### Changed / Fixed (English)
- The official exe is ~50 % faster. Settings save automatically; game audits are saved every half minute.
- A half-written save state no longer destroys the previous one or breaks the game when loaded.

## v0.1.1 — 2026-12-10

### Cambiado
- **Menos retraso en los controles:** la pulsación llega al juego en ~2 ms (antes ~17 ms).
- **Imagen más pareja:** cada cuadro sale a su tiempo, sin tirones.
- **Sincronía vertical activada por defecto:** quita el corte horizontal ("ola") al moverse el fondo.

### Changed (English)
- Less input lag (~2 ms instead of ~17 ms), steadier frame pacing, and vertical sync on by default (no more tearing).

## v0.1.0 — 2026-12-10

Primera versión pública. / First public release.

### Añadido
- Killer Instinct de arcade (1994) para Windows, con el sonido de la placa (DCS) emulado.
- **Launcher** con asistente de primera vez: eliges una carpeta o arrastras los archivos (set de MAME `kinst` o volcados de la placa) y cada pieza se reconoce por su contenido.
- Teclado y mando: cada jugador elige teclado, mando o ambos, y cambia cualquier tecla o botón.
- 1 vs 1 en el mismo PC u **online con rollback** (por IP).
- Aviso cuando hay una versión nueva en GitHub (se puede apagar).

### Added (English)
- Killer Instinct arcade (1994) for Windows with emulated DCS sound.
- Launcher with a first-run wizard: pick a folder or drop your files (MAME `kinst` set or board dumps); pieces are recognized by content.
- Keyboard and gamepad per player, remappable. Local 1 vs 1 and online rollback play (by IP). Update notice (can be turned off).
