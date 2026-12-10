# Launcher de KI1: diseño

Fecha: 2026-12-09 · Estado: **borrador para aprobar** · Alcance: solo Killer Instinct 1 (KI2 cuando KI1 esté terminado)

## 1. Objetivo

Que cualquier persona con su propio volcado de KI1 pueda:

1. Bajar un `.zip` desde GitHub Releases, descomprimirlo y abrir `ki1.exe`.
2. Señalar dónde están sus archivos (carpeta, `kinst.zip`, `kinst.chd`, `ki.img`...).
3. Jugar offline (1 jugador o 1 vs 1 local) u online con un **código de sala**, sin tocar archivos de configuración, compiladores ni puertos del router.

Nosotros damos la infraestructura (exe, servidor de salas). **Nunca** distribuimos ni enlazamos ROMs, discos o código generado a partir de ellos.

### Fuera de alcance (por ahora)

- KI2, otros juegos.
- Sala pública / lista de partidas abiertas, rankings, cuentas de usuario.
- Servidor de reenvío (relay) para redes que no permiten conexión directa: queda preparado, no se construye en la primera versión.
- Linux/macOS: el código es portable (SDL3), pero la primera versión publicada es solo Windows x64.
- Recompilación por el usuario: el exe publicado usa solo el intérprete (~300 fps sin ventana, sobra para 59 Hz).

## 2. Decisión principal: ImGui dentro de `ki1.exe`

Un solo ejecutable. Al abrirlo muestra el launcher (Dear ImGui sobre el mismo `SDL_Renderer` que ya usamos). Al darle **Jugar** la misma ventana pasa al juego; al terminar (Esc, fin de partida online, error de red) vuelve al launcher.

Por qué: un solo exe garantiza que el launcher y el emulador sean siempre la misma versión, lo que el online necesita (builds idénticas). Mismo lenguaje (C++), mismo CMake, sin runtime extra. Descartadas: pantalla ASCII estilo F10 (sin tildes ni campos de texto cómodos) y app web aparte (otra cadena de herramientas, dos piezas que pueden desincronizarse).

Las opciones de línea de comandos actuales (`--host`, `--join`, `--smoke`, etc.) se mantienen: si se pasa cualquiera, el exe salta el launcher y se comporta como hoy. Así las pruebas de `pipeline.ps1` siguen igual.

El menú F10 dentro del juego se queda (ajustes rápidos sin salir), pero pasa a dibujarse con ImGui y comparte código con las pestañas del launcher.

## 3. Lo que ve la persona

### Primera vez: asistente de 3 pasos

1. **Bienvenida** – qué es, que necesita su propio volcado, enlace al README.
2. **Tus archivos** – botón "Elegir carpeta o archivo..." (diálogo nativo de SDL3) y zona para arrastrar y soltar. El launcher examina todo lo que encuentre (ver §4) y muestra una lista:
   - ✅ Programa principal — versión **L1.5d** (`ki-l15d.u98`)
   - ✅ Sonido — 8 de 8 ROMs
   - ✅ Disco — reconocido (MAME `kinst.chd`) / reconocido (placa real, con datos de operador)
   - ❌ Falta X — qué archivo es y con qué nombre suele venir
3. **Preparar** – barra de progreso mientras copia y convierte (descomprimir el CHD tarda unos segundos). Después: "Listo. Prueba tus controles" → lleva a la pestaña Controles.

### Pantalla principal (pestañas)

| Pestaña | Contenido |
|---|---|
| **Jugar** | Botón grande Jugar (offline). Versión detectada del juego. Acceso a "Ajustes del operador" (los DIP switches: dificultad, sangre, monedas/free play). |
| **Online** | *Crear sala* → muestra un código de 6 caracteres (p. ej. `K7Q-M2X`) con botón copiar, y "Esperando rival...". *Unirse* → campo para el código. Abajo, en "Avanzado": IP directa, puerto, retardo de entrada. Estado de la conexión, ping y calidad. |
| **Controles** | Igual que el remapeo de F10 pero con el ratón: P1 y P2, teclado y mando, "presiona un botón...", restaurar valores. Prueba en vivo (los botones se iluminan). |
| **Video y sonido** | Pantalla completa, filtro, escala entera, scanlines, volumen, monitor (si hay varios). |
| **Archivos** | Estado del volcado, "Volver a examinar", "Cambiar archivos", carpeta de datos (abrir en el Explorador), borrar partidas guardadas/estados. |
| **Acerca de** | Versión del exe, aviso de actualización, licencias (MAME BSD-3, SDL3 zlib, ImGui MIT, fuente OFL), enlace al repo. |

Textos en español primero; las cadenas viven en una tabla para poder añadir inglés después. Se embebe una fuente libre con tildes y ñ (p. ej. Noto Sans, licencia OFL). Se maneja con ratón, teclado y mando (ImGui ya soporta navegación con mando), porque mucha gente juega desde el sofá.

## 4. Obtener los archivos ("el proceso de atrás")

### 4.1 Qué acepta

- Carpetas (se recorren con subcarpetas).
- `.zip` (set de MAME `kinst.zip`, o cualquier zip con los archivos adentro).
- `kinst.chd` suelto o dentro de un zip (`kinst-chd.zip`).
- Disco crudo o de Ultra64 (`ki.img` con cabecera de 13 bytes, como el de este PC).
- Archivos sueltos con cualquier nombre.

### 4.2 Cómo reconoce cada pieza

**Por contenido, nunca por nombre.** Cada archivo de 512 KB se identifica por su CRC32 contra la tabla de MAME (la misma que ya usa `ki_tool verify`), ampliada con todas las revisiones del programa que lista MAME. El disco se identifica por tamaño + firma de la partición del juego.

### 4.3 Qué guarda

Todo queda copiado en la **carpeta de datos**, en una forma única, para no depender de que la persona mueva o borre sus archivos originales:

```
<datos>/
  roms/  u98.bin  u10.bin ... u36.bin      (copias verificadas)
  disk/  ki.raw                            (sectores crudos, sin cabecera)
  disk/  ki.ovl                            (lo que el juego escribe; el original no se toca)
  config/ game.ini
  saves/  estados guardados
  library.json                             (qué se encontró, versiones, huellas)
```

Carpeta de datos: `%LOCALAPPDATA%\KI1Recomp\`. **Modo portátil**: si junto al exe existe un archivo `portable.txt`, se usa `.\data\` (para llevarlo en un pendrive).

### 4.4 Revisiones del juego

MAME conoce varias revisiones del programa (L1.5d, L1.4, L1.3, L1.1...). Hoy solo L1.5d está probada (es la de tu placa y la de tu set de MAME, idénticas byte a byte). Plan:

- L1.5d: soportada.
- Otras: se aceptan con un aviso "no probada" hasta que alguien las pruebe; se van marcando como soportadas en el registro.
- Online: los dos jugadores deben tener **la misma revisión**; el launcher lo dice claramente antes de conectar.

### 4.5 El disco y la huella online (cerrado el 2026-12-09)

Comprobado el 2026-12-09: el `kinst.chd` de MAME y el `ki.img` de la placa de este PC tienen el mismo tamaño (131 076 608 bytes de datos) pero **distinto contenido** (SHA1 crudo del CHD `a37a2c5e…` vs `c867000d…`). Lo esperado es que la diferencia esté en sectores con auditorías, récords y ajustes del operador, no en los gráficos ni en el código.

Hoy la huella de red (`content_hash`) incluye el disco completo, así que dos personas con discos legítimos distintos serían rechazadas. Solución, a decidir con datos del primer hito:

- **Opción 1 (preferida si la diferencia es solo de datos de operador):** la huella cubre ROMs + DCS + las zonas del disco que son del juego; las zonas de operador se excluyen. Además, en partidas online ambos arrancan con esas zonas **en blanco de fábrica** (el anfitrión impone su estado igual que hoy impone los DIP), para que la simulación sea idéntica.
- **Opción 2:** el launcher genera un disco "de fábrica" estándar a partir de cualquier disco válido, y el online usa siempre ese.

Si la diferencia resulta tocar datos del juego, se trata como otra revisión del disco (§4.4).

**Resultado (2026-12-09):** solo difieren 13 sectores, todos en **LBA 2-18** (zona de operador: el juego escribe ahí sus auditorías y ajustes); desde LBA 19 los datos del juego son idénticos. Se elige la **opción 1**: la huella excluye LBA 2-18 y el anfitrión envía esos 17 sectores (8 704 bytes) al invitado antes del cuadro 0.

## 5. Del launcher al juego

- El launcher arma un `RunConfig` (rutas, ajustes, modo offline/anfitrión/invitado, dirección del rival, retardo) y llama al mismo código que hoy arranca desde la línea de comandos. No hay proceso aparte.
- Al salir del juego se destruye la máquina y se vuelve al launcher sin cerrar la ventana.
- Errores (archivo faltante, rival desconectado, desincronización) vuelven al launcher con un mensaje claro y qué hacer, no con un cierre del programa.

## 6. Online con código de sala

### 6.1 Piezas

1. **Servidor de salas** (Cloudflare Worker + Durable Object, plan gratuito). Solo junta a dos personas: no ve ni guarda nada de la partida.
2. **STUN** público (p. ej. los de Google/Cloudflare) para que cada jugador sepa su dirección pública.
3. **Conexión directa UDP** con *hole punching*; luego el protocolo de rollback que ya existe (`netplay.cpp`), sin cambios en su núcleo.

### 6.2 Flujo

1. A pulsa *Crear sala*. Su exe consulta STUN, manda al servidor `{versión del protocolo, huella de contenido, dirección pública y local}` y recibe un código.
2. A le pasa el código a B (WhatsApp, Discord...).
3. B pulsa *Unirse*, escribe el código. El servidor comprueba que **versión y huella coinciden**; si no, responde por qué ("tu rival tiene otra versión del exe", "otra revisión del juego") y no los conecta.
4. Si coinciden, el servidor le da a cada uno la dirección del otro; ambos se mandan paquetes a la vez (hole punching, con reintentos durante ~5 s, probando también la dirección local por si están en la misma casa).
5. Conectados: handshake actual (HELLO/HELLO_ACK con huella), el anfitrión impone DIP y retardo, empieza la partida.
6. Si no se logra la conexión directa: mensaje explicando que su red no lo permite y sugiriendo "Avanzado → IP directa con puerto abierto". (Más adelante: relay.)

Códigos: 6 caracteres de un alfabeto sin confusiones (sin 0/O, 1/I/L), caducan a los 10 minutos o al conectarse. Límite de creación por IP para evitar abuso.

### 6.3 Ajustes de red y rendimiento

Con solo intérprete, resimular 8 cuadros cuesta ~27 ms, más que un cuadro (16,9 ms). Por eso:

- Retardo de entrada por defecto **automático según el ping** (p. ej. ping/2 en cuadros, mínimo 2), editable en Avanzado.
- Rollback máximo limitado por defecto a lo que quepa en un cuadro; medirlo en el hito de online y ajustar.
- Mejorar la velocidad del intérprete se deja como tarea aparte si las pruebas reales lo piden.

## 7. Versiones, builds idénticas y actualizaciones

- **GitHub Actions** compila en Windows en cada etiqueta `v*`: CMake + MSVC, SDL3 estático, `rec_empty.cpp` (sin código del juego), y sube a Releases un zip con `ki1.exe`, `README`, `LICENSES/` y `game.example.ini`. Nunca ROMs.
- La **versión del protocolo online** va en el exe; la huella de la sala la incluye. Dos exe con distinto protocolo no se conectan y el mensaje dice cuál actualizar.
- Builds reproducibles: el exe registra la versión y el commit; Acerca de los muestra.
- **Aviso de actualización**: al abrir, consulta la API pública de GitHub Releases (sin datos personales, con un User-Agent genérico); si hay una nueva, muestra un aviso con enlace. No se actualiza solo (en una primera versión).
- Sin firma digital: Windows mostrará "editor desconocido". El README explica cómo continuar. Firmar el exe queda como mejora futura.

## 8. Privacidad y legal

- El launcher no sube nada de los archivos de la persona; al servidor de salas solo llegan la huella (un hash), la versión y direcciones IP para conectar.
- Sin telemetría.
- Licencias incluidas: MAME (BSD-3, autor del DCS Aaron Giles), SDL3 (zlib), Dear ImGui (MIT), fuente (OFL).
- El README y el asistente dejan claro: hay que tener el volcado propio; no damos enlaces.

## 9. Cómo se prueba

- **Importación**: pruebas automáticas con los archivos de este PC en las combinaciones zip / chd / carpeta / img / nombres cambiados / un archivo faltante / un archivo corrupto. Resultado esperado: mismas copias en `<datos>` y mismo `library.json`.
- **CHD**: el disco extraído del `kinst.chd` debe dar el SHA1 crudo que trae el propio CHD (`a37a2c5e…`).
- **Huella online**: placa real vs MAME deben dar la misma huella (tras §4.5) y simular idéntico en la prueba de rollback de `pipeline.ps1 net`.
- **Launcher**: capturas automáticas de cada pestaña (como `KI_MENU_SHOT`) más una revisión a mano con teclado, ratón y mando.
- **Online real**: una partida entre dos casas distintas, y una con un jugador en datos móviles (para ver el caso sin conexión directa).
- **Regresión**: `pipeline.ps1` actual sigue pasando (el modo sin launcher no cambia).

## 10. Hitos

1. **Archivos**: leer zip y CHD (v5: zlib, lzma, huffman, flac), reconocimiento por contenido, carpeta de datos, `library.json`. Comparar disco de placa vs MAME sector por sector y cerrar §4.5 (nueva huella online). *Sin interfaz todavía*: se prueba por línea de comandos.
2. **Launcher base**: ImGui en el exe, asistente de primera vez, pestañas Jugar / Controles / Video y sonido / Archivos / Acerca de, ida y vuelta launcher ↔ juego. F10 pasa a ImGui.
3. **Online con código**: servidor de salas en Cloudflare, STUN, hole punching, pestaña Online, retardo automático, mensajes de error claros. Prueba entre dos casas.
4. **Publicación**: GitHub Actions, Releases, aviso de actualización, README para usuarios, licencias.
5. **Después**: relay para redes difíciles, otras revisiones del juego probadas, inglés, firma del exe, sala pública.

Cada hito actualiza `KI1_RECOMP.md` (nueva fase "Launcher y distribución").

## 11. Riesgos

| Riesgo | Qué hacemos |
|---|---|
| El disco de placa difiere del de MAME en datos del juego, no solo del operador | Se trata como revisión distinta; online solo entre iguales. Se sabe en el hito 1. |
| El intérprete no alcanza para rollbacks largos con ping alto | Retardo automático mayor; si hace falta, optimizar el intérprete. |
| Muchas redes no permiten conexión directa | Mensaje claro + IP directa; relay en el hito 5 si se ve que es común. |
| Antivirus marca el exe sin firmar | README; considerar firma si el proyecto crece. |
| Decodificar CHD (flac/huffman/lzma) añade código ajeno | Usar librerías chicas y con licencia compatible (p. ej. libchdr, BSD-3) en vez de escribirlo desde cero. |
