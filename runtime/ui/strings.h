// strings.h — textos de la interfaz (launcher, menú F10, avisos del contenido y de la red), en
// español e inglés, UTF-8. X(id, español, inglés). Los que llevan %s / %d se usan con fmt().
#pragma once
#include <string>
#include <vector>

#define KI_UI_STRINGS(X) \
    X(AppTitle, "Killer Instinct (recomp)", "Killer Instinct (recomp)") \
    X(Volume, "Volumen", "Volume") X(NoAudio, "(sin audio)", "(no audio)") \
    X(Fullscreen, "Pantalla completa", "Fullscreen") X(Filter, "Filtro", "Filter") \
    X(VSync, "Sincronía vertical (sin cortes)", "Vertical sync (no tearing)") \
    X(FilterSmooth, "suave", "smooth") X(FilterSharp, "nítido", "sharp") \
    X(IntScale, "Escalado entero", "Integer scaling") X(Scanlines, "Scanlines", "Scanlines") \
    X(ScanNone, "no", "off") X(ScanSoft, "suaves", "soft") X(ScanStrong, "fuertes", "strong") \
    X(CrtEffect, "Efecto CRT (curva y máscara)", "CRT effect (curve and mask)") \
    X(CrtOff, "no", "off") X(CrtSoft, "suave", "subtle") X(CrtStrong, "marcado", "strong") \
    X(SoundFilter, "Filtro de sonido", "Sound filter") \
    X(SoundRaw, "no (salida directa)", "off (direct output)") X(SoundCabinet, "como el mueble (más suave)", "like the cabinet (softer)") \
    X(Player1, "Jugador 1", "Player 1") X(Player2, "Jugador 2", "Player 2") X(Pad, "Mando", "Gamepad") \
    X(PlayWith, "Juega con", "Plays with") X(DevBoth, "teclado y mando", "keyboard and gamepad") \
    X(DevKeyboard, "solo teclado", "keyboard only") X(DevPad, "solo mando", "gamepad only") \
    X(PadNone, "ninguno", "none") X(PadDisconnected, "sin conectar", "not connected") \
    X(Keyboard, "Teclado", "Keyboard") X(PressKey, "pulsa tecla o botón", "press a key or button") \
    X(ResetControls, "Controles por defecto", "Default controls") \
    X(ControlsReset, "Controles por defecto puestos", "Default controls restored") \
    X(CaptureHelp, "Esc o mantener un botón del mando 1 s: cancela · Retroceso lo deja libre", \
                   "Esc or hold a gamepad button 1 s: cancel · Backspace: unassign") \
    X(BtnHQ, "Puño rápido", "Quick punch") X(BtnHM, "Puño medio", "Medium punch") X(BtnHF, "Puño fuerte", "Fierce punch") \
    X(BtnLQ, "Patada rápida", "Quick kick") X(BtnLM, "Patada media", "Medium kick") X(BtnLF, "Patada fuerte", "Fierce kick") \
    X(BtnUp, "Arriba", "Up") X(BtnDown, "Abajo", "Down") X(BtnLeft, "Izquierda", "Left") X(BtnRight, "Derecha", "Right") \
    X(BtnStart, "Start", "Start") X(BtnCoin, "Moneda", "Coin") \
    X(MenuTitle, "AJUSTES", "SETTINGS") X(TabVideoSound, "Video y sonido", "Video and sound") X(TabControls, "Controles", "Controls") \
    X(TabGame, "Juego", "Game") X(TabSaves, "Partidas", "Save states") \
    X(ResetGame, "Reiniciar el juego", "Restart the game") X(BackToGame, "Volver al juego", "Back to the game") \
    X(QuitToLauncher, "Salir al launcher", "Quit to the launcher") X(SaveFailed, "No se pudo guardar", "Could not save") \
    X(MenuHelp, "Esc o B: volver al juego · los ajustes se guardan solos", "Esc or B: back to the game · settings save automatically") \
    X(TabPlay, "Jugar", "Play") X(TabFiles, "Archivos", "Files") X(TabAbout, "Acerca de", "About") \
    X(Play, "JUGAR", "PLAY") X(PlayNeedFiles, "Faltan archivos: complétalos en la pestaña Archivos.", "Files are missing: add them in the Files tab.") \
    X(ProgramVersion, "Versión del juego", "Game version") X(NotTested, "(sin probar)", "(untested)") \
    X(UntestedWarning, "Esta versión no está probada en el recomp: puede fallar. Avísanos en GitHub si la juegas.", \
                       "This version is not tested in the recomp: it may fail. Tell us on GitHub if you play it.") \
    X(OperatorSettings, "Ajustes del operador", "Operator settings") \
    X(BloodLevel, "Sangre", "Blood") X(BloodNone, "nada", "none") X(BloodLow, "poca", "low") X(BloodMed, "media", "medium") X(BloodHigh, "mucha", "high") \
    X(BloodColor, "Color de la sangre", "Blood color") X(BloodRed, "roja", "red") X(BloodWhite, "blanca", "white") \
    X(Finishers, "Remates", "Finishing moves") X(DemoSounds, "Sonido en la demo", "Demo sounds") X(Warning, "Aviso al arrancar", "Warning screen") \
    X(FreePlay, "Juego libre", "Free play") X(Coinage, "Monedas por crédito", "Coinage") \
    X(DipsOnReset, "Los cambios de esta pestaña se aplican al reiniciar el juego.", "Changes on this tab apply when the game restarts.") \
    X(ApplyAndReset, "Aplicar y reiniciar", "Apply and restart") \
    X(Yes, "sí", "yes") X(No, "no", "no") \
    X(Slot, "Ranura %d", "Slot %d") X(SlotEmpty, "vacía", "empty") X(SaveHere, "Guardar", "Save") X(LoadSlot, "Cargar", "Load") \
    X(SlotSaved, "Guardado en la ranura %d", "Saved to slot %d") X(SlotLoaded, "Cargada la ranura %d", "Loaded slot %d") \
    X(SlotSaveFailed, "No se pudo guardar la ranura %d", "Could not save slot %d") \
    X(SlotLoadFailed, "La ranura %d está vacía o no se pudo leer", "Slot %d is empty or unreadable") \
    X(SlotSelected, "Ranura %d elegida", "Slot %d selected") \
    X(SavesHelp, "En el juego: F5 guarda y F9 carga la ranura elegida; F7 cambia de ranura.", \
                 "In game: F5 saves and F9 loads the selected slot; F7 changes slot.") \
    X(WizWelcomeTitle, "Bienvenido", "Welcome") \
    X(WizWelcomeText, "Para jugar necesitas los archivos de tu propia placa o el set de MAME (kinst.zip y kinst.chd). Este programa no los trae.", \
                      "To play you need the files from your own board or the MAME set (kinst.zip and kinst.chd). This program does not include them.") \
    X(WizFilesTitle, "Tus archivos", "Your files") \
    X(WizFilesText, "Elige la carpeta o los archivos donde los tienes, o arrástralos a esta ventana.", \
                    "Choose the folder or the files where you have them, or drag them onto this window.") \
    X(WizPrepareTitle, "Preparar", "Prepare") \
    X(WizPrepareText, "Se copian a la carpeta de datos del programa. El disco ocupa unos 131 MB.", \
                      "They are copied to the program's data folder. The disk takes about 131 MB.") \
    X(Next, "Siguiente", "Next") X(Back, "Atrás", "Back") X(ChooseFolder, "Elegir carpeta…", "Choose folder…") X(ChooseFiles, "Elegir archivos…", "Choose files…") \
    X(PieceOk, "listo", "ok") X(PieceMissing, "falta", "missing") X(Disk, "Disco duro", "Hard disk") X(Prepare, "Preparar", "Prepare") \
    X(Preparing, "Preparando…", "Preparing…") X(Scanning, "Examinando…", "Scanning…") X(Ready, "Listo", "Done") X(ErrorTitle, "Error", "Error") \
    X(DataFolder, "Carpeta de datos", "Data folder") X(Rescan, "Volver a examinar", "Scan again") X(AddFiles, "Agregar archivos…", "Add files…") \
    X(OpenDataFolder, "Abrir carpeta de datos", "Open data folder") X(DeleteSaves, "Borrar partidas guardadas", "Delete saved games") \
    X(ConfirmDeleteSaves, "¿Borrar las partidas guardadas? No se puede deshacer.", "Delete the saved games? This cannot be undone.") \
    X(Delete, "Borrar", "Delete") X(Cancel, "Cancelar", "Cancel") \
    X(SavesDeleted, "Partidas guardadas borradas", "Saved games deleted") X(NothingNew, "No encontré piezas nuevas", "No new pieces found") \
    X(Version, "Versión", "Version") \
    X(AboutText, "Recompilación de Killer Instinct (arcade, 1994). Cada jugador pone los archivos de su placa o de MAME.", \
                 "Recompilation of Killer Instinct (arcade, 1994). Each player supplies the files from their board or from MAME.") \
    X(Licenses, "Licencias", "Licenses") X(Protocol, "protocolo online", "online protocol") X(ProjectPage, "Página del proyecto", "Project page") \
    X(CheckUpdates, "Buscar actualizaciones al abrir", "Check for updates at startup") X(UpdateAvailable, "Hay una versión nueva:", "A new version is out:") \
    X(Download, "Descargar", "Download") X(Monitor, "Monitor", "Monitor") X(ReadyTryControls, "Listo. Prueba tus controles", "Done. Try your controls") \
    X(TryControls, "Pulsa un botón o tecla para probarlo: su fila se ilumina.", "Press a button or key to test it: its row lights up.") \
    X(Finishing, "Terminando…", "Finishing…") X(Quit, "Salir", "Quit") \
    X(Language, "Idioma / Language", "Idioma / Language") X(LangAuto, "automático", "automatic") \
    X(LicMame, "MAME (comportamiento de la placa y del sonido DCS) — BSD-3-Clause", "MAME (board and DCS sound behavior) — BSD-3-Clause") \
    X(LicLzma, "LZMA SDK — dominio público", "LZMA SDK — public domain") \
    X(PartProgram, "Programa (U98)", "Program (U98)") X(PartSound, "Sonido %s", "Sound %s") \
    X(IssueTwoPrograms, "hay varias versiones del programa; se usa %s (cámbiala en la pestaña Jugar)", "several program versions; using %s (change it on the Play tab)") \
    X(IssueNotKiChd, "es un CHD, pero no del disco de Killer Instinct", "is a CHD, but not the Killer Instinct disk") \
    X(IssueCantOpen, "no se pudo abrir", "could not be opened") X(IssueShortRead, "no se pudo leer entero", "could not be read completely") \
    X(IssueMissing, "no existe", "does not exist") X(IssueWalk, "no se pudo recorrer la carpeta entera: %s", "could not walk the whole folder: %s") \
    X(ErrWrite, "no se pudo escribir %s", "could not write %s") X(ErrDiskFull, "no se pudo escribir %s (¿disco lleno?)", "could not write %s (disk full?)") \
    X(ErrReplace, "no se pudo reemplazar %s", "could not replace %s") X(ErrGoneFromZip, "%s: ya no está en el zip", "%s: no longer in the zip") \
    X(ErrOpen, "no se pudo abrir %s", "could not open %s") X(ErrReadAll, "%s: no se pudo leer entero", "%s: could not be read completely") \
    X(ErrNoLibrary, "no hay biblioteca en %s: usa ki_tool import", "no library in %s: use ki_tool import") \
    X(ErrDamagedLibrary, "%s está dañado: vuelve a importar con ki_tool import", "%s is damaged: import again with ki_tool import") \
    X(ErrNoPieces, "no se encontró ninguna pieza de Killer Instinct", "no Killer Instinct piece was found") \
    X(ErrCreate, "no se pudo crear %s", "could not create %s") X(ErrChanged, "%s: cambió o está dañado", "%s: changed or damaged") \
    X(ErrNotKiDisk, "%s: no parece el disco de Killer Instinct", "%s: does not look like the Killer Instinct disk") \
    X(ErrSetAside, "no se pudo apartar %s", "could not move %s aside") X(ErrIncompleteLib, "la biblioteca de %s está incompleta: usa ki_tool import", "the library in %s is incomplete: use ki_tool import") \
    X(ErrNoProgram, "esa versión del programa no está en la carpeta de datos", "that program version is not in the data folder") \
    X(DiskUnknownOrigin, "desconocido (no verificado)", "unknown (not verified)") X(DiskRealBoard, "placa real (con datos de operador)", "real board (with operator data)") X(DiskMame, "MAME kinst.chd", "MAME kinst.chd") \
    X(NetSocket, "no se pudo crear el socket UDP", "could not create the UDP socket") \
    X(NetPort, "no se pudo usar el puerto UDP %s", "could not use UDP port %s") X(NetResolve, "no se pudo resolver %s", "could not resolve %s") \
    X(NetCancelled, "cancelado", "cancelled") X(NetTimeout, "nadie respondió (tiempo agotado)", "nobody answered (timed out)") \
    X(NetGuestNoAck, "el invitado no confirmó los datos del disco (tiempo agotado)", "the guest did not confirm the disk data (timed out)") \
    X(NetNoHostData, "no llegaron los datos del anfitrión", "the host's data did not arrive") \
    X(NetVersionMismatch, "el rival usa otra versión del exe o datos del juego distintos (los dos deben usar la misma versión de Releases)", \
                          "the opponent uses another exe version or different game data (both must use the same Releases version)") \
    X(NetBadSize, "el anfitrión mandó un tamaño de datos inválido", "the host sent an invalid data size") \
    X(NetRejected, "el anfitrión rechazó la conexión: tienen distinta versión del exe o del juego", "the host refused the connection: different exe or game version") \
    X(NetBadData, "los datos del disco del anfitrión llegaron dañados", "the host's disk data arrived damaged") \
    X(RoomNoServer, "no hay servidor de salas configurado: usa el modo por IP (Avanzado)", "no room server is set up: use IP mode (Advanced)") \
    X(RoomServerDown, "no se pudo hablar con el servidor de salas (¿hay internet?)", "could not reach the room server (are you online?)") \
    X(RoomBadCode, "ese código no es válido (son 6 letras y números, como K7Q-M2X)", "that code is not valid (6 letters and digits, like K7Q-M2X)") \
    X(RoomNotFound, "no existe esa sala o ya caducó (duran 10 minutos)", "that room does not exist or has expired (rooms last 10 minutes)") \
    X(RoomFull, "esa sala ya tiene dos jugadores", "that room already has two players") \
    X(RoomVersion, "el anfitrión usa la versión %s y tú otra: los dos deben usar la misma versión de Releases", "the host uses version %s and you another: both must use the same Releases version") \
    X(RoomBuild, "misma versión, pero el exe o los datos del juego del anfitrión son distintos a los tuyos", "same version, but the host's exe or game data differ from yours") \
    X(RoomTooMany, "demasiados intentos seguidos: espera un minuto", "too many tries in a row: wait a minute") \
    X(RoomNoPunch, "no se pudo abrir la conexión directa entre los dos (alguna red la bloquea): prueba el modo por IP con el puerto 7845 abierto", "could not open a direct connection (a network blocks it): try IP mode with port 7845 forwarded") \
    X(RoomStun, "buscando tu dirección en internet...", "finding your internet address...") \
    X(RoomContacting, "hablando con el servidor de salas...", "talking to the room server...") \
    X(RoomWaiting, "esperando al rival. Pásale este código:", "waiting for the opponent. Give them this code:") \
    X(RoomPunching, "conectando directo con el rival...", "connecting directly to the opponent...") \
    X(RoomCopy, "Copiar", "Copy") X(RoomCopied, "código copiado", "code copied") \
    X(RoomCreate, "Crear sala", "Create room") X(RoomJoin, "Unirse", "Join") X(RoomCodeLabel, "Código de sala", "Room code") \
    X(RoomHelp, "Uno crea la sala y le pasa el código al otro. No hace falta abrir puertos.", "One player creates the room and gives the code to the other. No port forwarding needed.") \
    X(NetAdvanced, "Avanzado (por IP)", "Advanced (by IP)") X(NetHostIp, "Ser anfitrión por IP", "Host by IP") \
    X(NetJoinIp, "Unirse por IP", "Join by IP") X(NetAddress, "IP:puerto del anfitrión", "Host IP:port") \
    X(NetDelay, "Retardo de entrada", "Input delay") X(NetDelayAuto, "automático (según el ping)", "automatic (from ping)") \
    X(NetDelayFrames, "%d cuadros", "%d frames") X(TabOnline, "Online", "Online") \
    X(ErrMakeDir, "no se pudo crear la carpeta %s", "could not create the folder %s") \
    X(ErrOperatorZone, "no se pudo aplicar la zona de operador", "could not apply the operator zone") \
    X(TitleSlot, "ranura %d", "slot %d") X(TitleHint, "F10: ajustes", "F10: settings")

enum class S {
#define KI_UI_ENUM(id, es, en) id,
    KI_UI_STRINGS(KI_UI_ENUM)
#undef KI_UI_ENUM
    Count
};

enum class Lang { Es, En };

const char* tr(S id);
// tr() con un argumento: "%s" o "%d" en el texto.
std::string fmt(S id, const std::string& arg);
std::string fmt(S id, int arg);

void set_language(Lang l);
Lang language();
// "auto" | "es" | "en" (game.ini [launcher] language). "auto" usa el idioma del sistema.
Lang parse_language(const std::string& v, Lang system);
// Primera preferencia del sistema que sea español o inglés (el resto -> inglés).
Lang lang_from_locales(const std::vector<std::string>& langs);
