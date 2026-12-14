# Killer Instinct (arcade) — recomp for Windows

*Español: [README.md](README.md).*

A recompilation of the **Killer Instinct arcade game (1994)** for Windows. Play with keyboard or gamepad, 1 vs 1 on the same PC or online with rollback, with the board's DCS sound emulated. The program speaks English and Spanish: it follows your Windows language, or choose it in **About**.

> **The game is not included.** You need your own dumps: the MAME `kinst` set (`kinst.zip` + `kinst.chd`) or the dumps of your board (U98 program ROM, U10–U13 and U33–U36 sound ROMs, and the hard disk image). No links are given here.

## Getting started

1. Download the latest `KI1Recomp-…-windows-x64.zip` from **[Releases](https://github.com/MatiasSeb/Killer-Recomped-Arcade/releases)** and unzip it anywhere.
2. Open `ki1.exe`. Windows may show *"Windows protected your PC"* because the exe is not signed: click **More info → Run anyway**.
3. The wizard asks where your files are. Choose a folder or drag the files onto the window. Each piece is recognized by its content, so file names do not matter. They are copied once to `%LOCALAPPDATA%\KI1Recomp`; your originals are never touched.
4. Check the controls and press **Play**.

To keep everything in one folder (a USB stick, for example), create an empty `portable.txt` next to `ki1.exe`. Data then goes to `data\` next to the exe.

## Default controls

| Action | Player 1 | Player 2 | Gamepad |
|---|---|---|---|
| Move | Arrows | Num 8 / 5 / 4 / 6 | D-pad or stick |
| Quick / medium / fierce punch | Q / W / E | Insert / Home / Page Up | X / Y / RB |
| Quick / medium / fierce kick | A / S / D | Delete / End / Page Down | A / B / RT |
| Start / Coin | 1 / 5 | 2 / 6 | Start / Back |

Each player chooses in the launcher (**Controls** tab, or **F10** in game) whether they play with **keyboard and gamepad**, **keyboard only** or **gamepad only**, and which gamepad. To change a key or button, click the action and press the new key or button. **Esc**, or holding a gamepad button for 1 second, cancels; **Backspace** unassigns it.

Keys during the game:

| Key | Action |
|---|---|
| F10 | Settings |
| F11 | Fullscreen |
| F12 | Screenshot |
| F5 / F9 | Save / load the game in the selected slot |
| F7 | Change slot (1–10) |
| F3 | Restart |
| F1 | Board test switch |
| Esc | Quit (back to the launcher if you started from it) |

## Settings during the game (F10)

- **Video and sound:** volume, monitor, fullscreen, filter, vertical sync, scanlines, **CRT effect** (tube curve, phosphor mask and darker corners; *subtle* or *strong*) and **sound filter** (*like the cabinet*, softer; off sounds exactly like MAME).
- **Controls:** same as in the launcher.
- **Game:** blood, blood color, finishing moves, demo sounds, warning screen, free play and coinage table. They apply when the game restarts (**Apply and restart**).
- **Save states:** 10 slots with thumbnail and date.

Settings save automatically when you close the menu. The audits and settings the game itself writes to its hard disk are saved every half minute, so nothing is lost if the PC shuts down.

If you imported **several program versions** (U98: L1.5d, L1.4, L1.3, proto 4.7…), choose which one to play in **Play → Game version**. Only L1.5d is tested; the others are marked *(untested)*. If you play one, tell us on GitHub how it went.

## Online

Launcher **Online** tab: one player presses **Create room** and gives the code (for example `K7Q-M2X`) to the other, who types it and presses **Join**. No IP addresses or port forwarding needed. Codes last 10 minutes.

```powershell
.\ki1.exe --room-create            # player 1: shows the code
.\ki1.exe --room-join K7Q-M2X      # player 2
```

**Input delay** is automatic (half the ping, at least 2 frames); you can set it in the Online tab or with `--delay n`.

If one of the networks blocks a direct connection (some office or mobile-data networks do), IP mode is still under **Online → Advanced**. There the host needs UDP port 7845 open or forwarded:

```powershell
.\ki1.exe --host            # player 1
.\ki1.exe --join 1.2.3.4    # player 2
```

Both must use **the same version** of the exe and the same game data. Otherwise the connection is refused and the message says what does not match (with rooms, also which version the host has). The room server only introduces the two players; the match runs directly between the two PCs ([docs/salas.md](docs/salas.md)).

The launcher tells you when a new version is on Releases. It only asks GitHub's public API and sends nothing about you. Turn it off in **About**.

## Common problems

- **A piece says "missing" in the Files tab:** that piece of the game is missing. Add the file that contains it.
- **The game runs slowly:** the Releases exe uses the interpreter (it cannot contain code derived from the game). Any PC from the last 10 years runs it at full speed. If not, try turning fullscreen and the CRT effect off.
- **The image shows a "wave" or a horizontal cut:** turn on **Vertical sync** in *Video and sound* (on by default since v0.1.1). Fullscreen (F11) looks even better, especially with G-Sync or FreeSync.
- **Why does it say 59 fps?** The original board makes 58.98 frames per second. That is the game's real speed: more fps would make it run faster. On a 120 Hz or faster monitor each frame is simply shown several times.
- **The gamepad does not respond:** connect it before opening the game and pick it in **Controls → Gamepad**.

## Development

All the technical work (the hardware, how the recompilation works, findings and phases) is in **[KI1_RECOMP.md](KI1_RECOMP.md)** (Spanish).

Building needs CMake, Ninja and clang (llvm-mingw). SDL3 comes from the toolchain if present, or is built from source with `-DKI_FETCH_SDL3=ON`.

```powershell
.\tools\pipeline.ps1 all     # build, verify, capture while playing, recompile
.\tools\pipeline.ps1 play
```

The recompiled code (`generated/`) comes from your own ROM and is never uploaded to the repository or to Releases. The official exe is built with `-DKI_USE_GENERATED=OFF`, with LTO and the PGO profile in `pgo/` (`.\tools\pipeline.ps1 pgo` regenerates it).

## License

This project's code is MIT ([LICENSE](LICENSE)). Third-party libraries have their own licenses, in [LICENSES/](LICENSES/). Killer Instinct is a trademark of Nintendo; this project is not affiliated with Nintendo or Rare.
