# ki1-recomp

Recompilación estática (híbrida) del **Killer Instinct de arcade (1994)** para Windows:
teclado y mando, 1vs1 local, sonido de la placa DCS emulado y online 1vs1 con rollback (`--host` / `--join <ip>`). Necesitas tus propios volcados (ROM U98, ROMs de
sonido U10-U36 e imagen del disco duro).

```powershell
.\tools\pipeline.ps1 all     # compilar, verificar, capturar jugando, recompilar
.\tools\pipeline.ps1 play
```

**Para jugar:** abre `ki1.exe` y sigue el asistente: le indicas dónde están tus archivos (el set de
MAME `kinst.zip` + `kinst.chd`, o los volcados de tu placa) y los prepara una sola vez.

Desde la línea de comandos:

```powershell
.\build\ki_tool.exe import <carpetas, zips o .chd> --data "$env:LOCALAPPDATA\KI1Recomp"
.\build\ki1.exe --data "$env:LOCALAPPDATA\KI1Recomp"
```

Cada pieza se reconoce por su contenido (no por el nombre) y se copia; tus archivos no se tocan.

Todo el desarrollo, el hardware, los hallazgos y las fases están en **[KI1_RECOMP.md](KI1_RECOMP.md)**.
