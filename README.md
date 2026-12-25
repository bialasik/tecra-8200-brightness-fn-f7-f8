# Tecra 8200 brightness (Fn+F7 / Fn+F8) and display stretch (Fn+F9) on Windows 98

[![Build](https://github.com/bialasik/tecra-8200-brightness-fn-f7-f8/actions/workflows/build.yml/badge.svg)](https://github.com/bialasik/tecra-8200-brightness-fn-f7-f8/actions/workflows/build.yml)

`BRIGHT.EXE` is an 8 KB background program for the Toshiba Tecra 8200. It lets you change the
LCD backlight with **Fn+F7 (darker)** and **Fn+F8 (brighter)** on Windows 98 without
Toshiba's utilities. It has 8 levels, no visible window and no installer.

**Fn+F9** turns the LCD display stretch on and off: whether a game or program that runs below
1024×768 fills the panel or is shown centered with a black border. It works at any time, also
in the middle of a full-screen game.

## Why

Windows 98 SE runs the Tecra 8200 in ACPI mode. The BIOS then leaves the Fn hotkeys to the
OS driver of Toshiba's `TOS6200` ACPI device, which Windows 98 does not have (it shows up as
"Unknown device"). The Fn keys report a key code and nothing else happens. `BRIGHT.EXE`
picks up that code and sets the brightness through the same Toshiba BIOS interface (HCI)
that the machine's ACPI tables use.

It does not depend on any graphics driver and works with the original Trident driver too. The
display stretch goes through the laptop's video BIOS.

## Download

Get `BRIGHT.EXE` from the
[latest release](https://github.com/bialasik/tecra-8200-brightness-fn-f7-f8/releases/latest).
`BRIGHT.EXE.sha256` next to it holds its SHA-256 checksum.

## Install

1. Copy `BRIGHT.EXE` to any folder, e.g. `C:\BRIGHT\BRIGHT.EXE`.
2. Put a shortcut to it in the Startup folder (`C:\WINDOWS\Start Menu\Programs\StartUp`):
   drag `BRIGHT.EXE` there with the right mouse button and choose "Create Shortcut(s) Here".
3. Start it once by double-clicking, or log on again.

To update, run `BRIGHT /q`, replace `BRIGHT.EXE` and start it again.

To uninstall, run `BRIGHT /q`, then delete the shortcut, `BRIGHT.EXE` and `BRIGHT.INI`.

## Usage

| Command | What it does |
| --- | --- |
| `BRIGHT` | runs in the background (single instance): Fn+F7 darker, Fn+F8 brighter, Fn+F9 display stretch on/off |
| `BRIGHT /k DN UP [ST]` | the same with other keys, as hex scan codes (e.g. `/k 40 41` for Fn+F6 / Fn+F7); `ST` is the stretch key |
| `BRIGHT /q` | stops the background instance |
| `BRIGHT /g [file]` | shows the current level (0–7); the exit code is the level |
| `BRIGHT /s N [file]` | sets level N (0–7) |
| `BRIGHT /e [0\|1] [file]` | shows the display stretch or sets it (1 = on, 0 = off); the exit code is the state |
| `BRIGHT /w file sec [c]` | diagnostics: logs the Fn key codes and BIOS event bytes for `sec` seconds |

Without a file, `/g`, `/s` and `/e` show the result in a message box.

After the first Fn+F9 the program keeps the choice in `BRIGHT.INI` next to `BRIGHT.EXE` and
applies it at every start. Until then the value from the BIOS SETUP stays in force. Delete
`BRIGHT.INI` to go back to it. `/e` does not change the file.

The program checks the BIOS signature (`TECRA8200` and `TOSHIBA`) before it touches anything.
On another computer it exits with code 253 and changes nothing.

## Building

Requires the MinGW-w64 i686 cross compiler (`i686-w64-mingw32-gcc`) and Python 3, e.g.
`brew install mingw-w64` on macOS.

```sh
make            # build/bright.exe, checked by tools/pecheck.py for Windows 98 compatibility
```

The program does not use the C runtime and imports only `kernel32.dll` and `user32.dll`.

GitHub Actions builds every push the same way (macOS runner, `brew install mingw-w64`) and keeps
`BRIGHT.EXE` as a workflow artifact. Pushing a version tag such as `v1.2.3` also publishes a
release with `BRIGHT.EXE` and its checksum. Tags such as `v1.2.3-rc.1` create prereleases.

## Cost

In the background the program wakes up every 100 ms and reads one byte of BIOS memory. It
does not call the BIOS until you press one of its keys. Quake 3 Arena Demo, `timedemo demo001`,
640×480 window, runs alternating with and without the program:

| Run | with BRIGHT.EXE | without |
| --- | --- | --- |
| 1 | 57.5 fps | 57.6 fps |
| 2 | 57.5 fps | 57.5 fps |
| 3 | 57.5 fps | 57.6 fps |

The difference is within the game's 0.1 fps resolution.

The display stretch is done by the panel output of the graphics chip. The same demo in 640×480
full screen ran at 62.4 and 61.8 fps with it, 62.5 and 62.7 fps without.

## Limitations

- Tested on one Tecra 8200 with BIOS 1.50 under Windows 98 SE.
- The program shares a BIOS mailbox with the ACPI interpreter. If the two collide, one key
  press may be ignored. This is very unlikely and harmless, but not measured. See
  [docs/technical-notes.md](docs/technical-notes.md).
- Not checked yet: the display stretch in a full-screen MS-DOS window and after resume from
  standby.
- Not checked yet: whether the BIOS keeps the level across a reboot, resume from standby or
  switching between AC and battery. The program always starts from the current level.

## Plans

- A version without polling: a small WDM driver for the `TOS6200` device that ACPI wakes up
  on Fn presses. It would have zero idle cost. The trade-off: once the BIOS sends Fn events to
  that device, it also sends SelectBay events there. Hot-swapping a bay device would then go
  unnoticed until a restart.

## How it works

[docs/technical-notes.md](docs/technical-notes.md) describes the BIOS interface found in the
Tecra's DSDT and the key codes measured on the machine. It also covers the program's design.

## License

MIT, see [LICENSE](LICENSE).
