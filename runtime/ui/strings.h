// strings.h — textos de la interfaz (launcher y menú F10), en español, UTF-8.
#pragma once

#define KI_UI_STRINGS(X) \
    X(AppTitle, "Killer Instinct (recomp)") \
    X(Volume, "Volumen") X(NoAudio, "(sin audio)") \
    X(Fullscreen, "Pantalla completa") X(Filter, "Filtro") X(VSync, "Sincronía vertical (sin cortes)") X(FilterSmooth, "suave") X(FilterSharp, "nítido") \
    X(IntScale, "Escalado entero") X(Scanlines, "Scanlines") X(ScanNone, "no") X(ScanSoft, "suaves") X(ScanStrong, "fuertes") \
    X(Player1, "Jugador 1") X(Player2, "Jugador 2") X(Pad, "Mando") X(PlayWith, "Juega con") X(DevBoth, "teclado y mando") X(DevKeyboard, "solo teclado") X(DevPad, "solo mando") X(PadNone, "ninguno") X(PadDisconnected, "sin conectar") \
    X(Keyboard, "Teclado") X(PressKey, "pulsa tecla o botón") X(ResetControls, "Controles por defecto") \
    X(ControlsReset, "Controles por defecto puestos") X(CaptureHelp, "Esc o mantener un botón del mando 1 s: cancela · Retroceso lo deja libre") \
    X(BtnHQ, "Puño rápido") X(BtnHM, "Puño medio") X(BtnHF, "Puño fuerte") \
    X(BtnLQ, "Patada rápida") X(BtnLM, "Patada media") X(BtnLF, "Patada fuerte") \
    X(BtnUp, "Arriba") X(BtnDown, "Abajo") X(BtnLeft, "Izquierda") X(BtnRight, "Derecha") \
    X(BtnStart, "Start") X(BtnCoin, "Moneda") \
    X(MenuTitle, "AJUSTES") X(TabVideoSound, "Video y sonido") X(TabControls, "Controles") \
    X(ResetGame, "Reiniciar el juego") X(SaveIni, "Guardar en game.ini") X(BackToGame, "Volver al juego") \
    X(QuitToLauncher, "Salir al launcher") X(SavedIn, "Guardado en ") X(SaveFailed, "No se pudo guardar") \
    X(MenuHelp, "Esc o B: volver al juego") \
    X(TabPlay, "Jugar") X(TabFiles, "Archivos") X(TabAbout, "Acerca de") \
    X(Play, "JUGAR") X(PlayNeedFiles, "Faltan archivos: complétalos en la pestaña Archivos.") \
    X(ProgramVersion, "Versión del programa") X(NotTested, "(sin probar)") \
    X(OperatorSettings, "Ajustes del operador") \
    X(BloodLevel, "Sangre") X(BloodNone, "nada") X(BloodLow, "poca") X(BloodMed, "media") X(BloodHigh, "mucha") \
    X(BloodColor, "Color de la sangre") X(BloodRed, "roja") X(BloodWhite, "blanca") \
    X(Finishers, "Remates") X(DemoSounds, "Sonido en la demo") X(Warning, "Aviso al arrancar") X(FreePlay, "Juego libre") \
    X(Yes, "sí") X(No, "no") \
    X(WizWelcomeTitle, "Bienvenido") \
    X(WizWelcomeText, "Para jugar necesitas los archivos de tu propia placa o el set de MAME (kinst.zip y kinst.chd). Este programa no los trae.") \
    X(WizFilesTitle, "Tus archivos") X(WizFilesText, "Elige la carpeta o los archivos donde los tienes, o arrástralos a esta ventana.") \
    X(WizPrepareTitle, "Preparar") \
    X(WizPrepareText, "Se copian a la carpeta de datos del programa. El disco ocupa unos 131 MB.") \
    X(Next, "Siguiente") X(Back, "Atrás") X(ChooseFolder, "Elegir carpeta…") X(ChooseFiles, "Elegir archivos…") \
    X(PieceOk, "listo") X(PieceMissing, "falta") X(Disk, "Disco duro") X(Prepare, "Preparar") \
    X(Preparing, "Preparando…") X(Scanning, "Examinando…") X(Ready, "Listo") X(ErrorTitle, "Error") \
    X(DataFolder, "Carpeta de datos") X(Rescan, "Volver a examinar") X(AddFiles, "Agregar archivos…") \
    X(OpenDataFolder, "Abrir carpeta de datos") X(DeleteSaves, "Borrar partidas guardadas") \
    X(ConfirmDeleteSaves, "¿Borrar las partidas guardadas? No se puede deshacer.") X(Delete, "Borrar") X(Cancel, "Cancelar") \
    X(SavesDeleted, "Partidas guardadas borradas") X(NothingNew, "No encontré piezas nuevas") \
    X(Version, "Versión") \
    X(AboutText, "Recompilación de Killer Instinct (arcade, 1994). Cada jugador pone los archivos de su placa o de MAME.") \
    X(Licenses, "Licencias") X(Protocol, "protocolo online") X(ProjectPage, "Página del proyecto") X(CheckUpdates, "Buscar actualizaciones al abrir") X(UpdateAvailable, "Hay una versión nueva:") X(Download, "Descargar") X(Monitor, "Monitor") X(ReadyTryControls, "Listo. Prueba tus controles") X(TryControls, "Pulsa un botón o tecla para probarlo: su fila se ilumina.") X(Finishing, "Terminando…") X(Quit, "Salir")

enum class S {
#define KI_UI_ENUM(id, text) id,
    KI_UI_STRINGS(KI_UI_ENUM)
#undef KI_UI_ENUM
    Count
};

const char* tr(S id);
