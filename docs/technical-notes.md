# Technical notes

These are notes from 21 December 2026 on a Toshiba Tecra 8200 (BIOS 1.50, 06/21/01) running
Windows 98 SE in ACPI mode, with no Toshiba utilities installed. Each finding is marked
**certain** (measured on the machine), **likely** or **to check**.

## Starting point

- The Toshiba device `ACPI\*TOS6200` (`\_SB.VALD` in the DSDT) has no driver: class Unknown,
  `ConfigFlags` 0x40.
- Fn+F6, Fn+F7 and Fn+F8 do nothing. In ACPI mode the BIOS does not change the brightness
  itself. It only reports an event and expects a driver to act. **Certain:** the level stayed
  at 7 over a dozen presses.

## BIOS interface (from the DSDT)

The ACPI tables were read from physical memory with a small dynamic VxD and disassembled with
`iasl -d`. The dump is not part of this repository.

| Table | Location / value |
| --- | --- |
| RSDP | `0xF0270` |
| RSDT | `0x07F60000` |
| DSDT | `0x07F600C8`, 29 397 bytes, OEM `TOSHIB 8200`, revision 20001220 |
| FACP | `SMI_CMD` = 0xB2, `ACPI_ENABLE` = 0x71, `ACPI_DISABLE` = 0x70 |

Because port 0xB2 is also the ACPI on/off switch, the program must never write arbitrary
values to it.

### HCI mailbox

The DSDT declares the region `SRAM` in BIOS memory at 0xEE800, 0x1800 bytes. Its `SMBR`
method fills in the input registers, then writes 0xB2 to port 0xB2 (field `TRP4`), which
raises an SMI. The results are read back from the output fields.

| Address | Field | Meaning |
| --- | --- | --- |
| 0xEE800–0xEE814 | IEAX, IEBX, IECX, IEDX, IESI, IEDI | input: function, HCI register, value, ... |
| 0xEE820–0xEE834 | OEAX, OEBX, OECX, ... | output: OEAX = status (0 = success), OECX = value |
| 0xEEC02 bit 0 | GP70 | Fn key event (cleared by `_L08`) |
| 0xEEC05 bit 1 | VALF | set by `VALD.ENAB`; only then does `_L08` issue `Notify (VALD, 0x80)` |
| 0xEED00 | HKCD | code of the last Fn key |

The HCI functions are the same as on other Toshiba laptops: 0xFE00 reads, 0xFF00 writes.
Register 0x2A is the LCD brightness. `VALD.GHCI` uses the same mailbox, including IESI and
IEDI.

The DSDT also has `_BCL` (levels 10, 30, 50, 80 and 100 %) and `_BCM` (percent × 0xFFFF / 100
sent to HCI 0x2A). Windows 98 does not use them.

### Fn keys

On Fn+Fx the BIOS (in SMM) does three things:

1. stores the scan code of Fx in HKCD;
2. sets GP70;
3. raises GPE 8.

With VALF = 0, `_L08` only checks for the codes 0x3D and 0x3F (Fn+F5, display switch).

Measured with `BRIGHT /w` (**certain**):

| Key | Make | Break |
| --- | --- | --- |
| Fn+F6 | 0x40 | 0xC0 |
| Fn+F7 | 0x41 | 0xC1 |
| Fn+F8 | 0x42 | 0xC2 |
| Fn+F9 | 0x43 | 0xC3 (likely, not logged) |

- Holding a key for 3 s gives one make code and one break code, with no repeats.
- F8 without Fn does not change HKCD.
- A short press lasts 80–100 ms.
- Clearing HKCD from the program is harmless: later presses show up again.
- ACPI uses the mailbox only for GPE 8 (call 0xFF00 with IEBX 0x0220B10B). That happened
  3–8 times during a 60 s test with key presses, and rarely otherwise.

### Brightness levels

HCI 0x2A takes and returns the level in bits 15..13: 8 levels, from 0x0000 to 0xE000.

- All 8 levels look different on screen (**certain**).
- At level 0 the screen is dark but readable (**certain**).
- The level was 7 before the tests.

## Program design

- **Polling:** a hidden window with `WM_TIMER` every 100 ms. Each tick reads HKCD with a plain
  memory read and no SMI, so the program does not call the BIOS while idle.
- **When it steps:** on the make code of one of its keys. It also steps on a break code when
  no make code of the same key was handled before it, because the make code may be overwritten
  before it is read. HKCD is cleared after the read. Codes of other keys, e.g. 0x3F, are left
  alone.
- **BIOS calls:** a press costs two HCI calls (read the level, write the new one), i.e. two
  SMIs. The program always starts from the current level, so changes from elsewhere don't
  confuse it.
- **Priority:** the thread runs at `THREAD_PRIORITY_HIGHEST` so the keys also work during
  games. The work per tick takes microseconds.
- **Single instance and shutdown:** only one instance runs (mutex `TecraBrightOnce`).
  `BRIGHT /q` closes it with `WM_CLOSE`. The hidden window also receives the shutdown messages.
- **Safety check:** before touching the mailbox the program checks the BIOS signature:
  `TECRA8200` at 0xFDFFB and `TOSHIBA` at 0xFE010 (Linux's `toshiba.c` checks the same place).
  On another computer it exits with code 253 and changes nothing.
- **Why a Win32 program can do this:** Windows 98 maps the first megabyte of the system VM at
  linear addresses equal to the physical ones. Win32 programs may access it and write to port
  0xB2. A read from the program matches a read of physical memory through a VxD (**certain**).

## Display stretch (Fn+F9)

Notes from 25 December 2026. The code is in `stretch.c` and independent of the brightness code.

### Video BIOS function

The Trident video BIOS (1.60) of the Tecra 8200 has a function for the stretch. It was found by
reading the BIOS and then run in an emulator with modelled VGA ports before it was used on the
machine.

| INT 10h | Value |
| --- | --- |
| AX | 0x120C |
| BL | 0x14 |
| BH | 0 = read, 1 = set |
| CL bit 0 | for BH = 1: 1 = stretch, 0 = center |
| returns | AX = 0, CL bit 0 = current state |

- The state is bit 0 of graphics register 0x5D (port 0x3CE). The BIOS checks it at every mode
  set. At power-on it asks the system BIOS for the SETUP value (INT 15h AX = 0x5F05).
- The function reprograms the panel at once, without a mode set (**certain**): registers
  GR52/GR53 change from 0xA0 (center) to 0xA3 (stretch).
- In 640×480 and 800×600 it also writes other panel timings to the shadow CRTC registers, so
  setting GR52/GR53 alone would not be enough (**likely**, from the emulator).
- The choice survives mode changes (**certain**): it was still on after a 640×480 game returned
  to the 1024×768 desktop.
- Turning it off restores the previous register values (**certain**, compared on the desktop).

### Calling it from Win32

`stretch.c` uses DPMI function 0x0300 (simulate real mode interrupt) through `VxDCall`
0x002A0029, the DPMI entry that VWIN32 offers to Win32 code. The BIOS then runs in the system
VM. The register structure is passed as a 16:16 pointer from `MapLS`. The call is made under the
Win16 lock, which GDI and DirectDraw also hold while they use the graphics chip.

## Cost

Quake 3 Arena Demo, `timedemo demo001`, 640×480×16 window, runs alternating with and without
the program: 57.5 / 57.5 / 57.5 fps with it, 57.6 / 57.5 / 57.6 fps without. That is within
the game's resolution (0.1 fps; 1346 frames in 23.4 s).

## Sharing the mailbox with ACPI (likely, not measured)

The program and the AML (`SMBR`) share the mailbox. The program's write of six registers
followed by `out 0xB2` is not atomic.

- **If the program is preempted:** suppose Windows preempts the program's thread just before
  the `out` and ACPI runs its own `SMBR` in between. The program then repeats ACPI's last call
  instead of its own. One key press is lost. The repeated call is the event fetch from `_L08`,
  the only call seen in the measurements. The window is a few instructions long and ACPI uses
  the mailbox rarely.
- **If the AML is preempted:** the program assumes that AML running in ring 0 is not preempted
  by a ring-3 thread (**to check**). If it were, ACPI could once read the program's result
  instead of its own.
- **A complete fix** would make the HCI call from a VxD with interrupts disabled. At the
  current risk it is not worth it.

## Without polling (plan)

Toshiba's own design uses a driver for `TOS6200`. The driver calls `VALD.ENAB`, which sets
VALF and enables HCI system events. ACPI then notifies the driver on every Fn event, and the
driver reads the key with `VALD.INFO` (HCI 0xFE00 / 0x16). A WDM driver could do the same
and set the brightness through `VALD.GHCI`.

- **Idle cost:** zero.
- **No mailbox race:** all calls go through the ACPI interpreter.
- **The interface is available (likely):** Windows 98's own battery driver `CMBATT.SYS`
  contains `GUID_ACPI_INTERFACE_STANDARD` and `IOCTL_ACPI_EVAL_METHOD`.
- **Trade-off:** with VALF = 1, `_L08` sends the SelectBay events (GP64) to `VALD` instead of
  notifying the IDE controller. Hot-swapping a bay device would go unnoticed until a restart.

## Open questions

- Whether the BIOS keeps the level across a reboot, resume from standby and switching
  between AC and battery.
- Fn+F6 (0x40) is free.
