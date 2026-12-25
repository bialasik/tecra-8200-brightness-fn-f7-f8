/*
 * BRIGHT.EXE: LCD backlight brightness with the Fn keys on a Toshiba Tecra 8200 running
 * Windows 98. Original code, written from the interface described in this Tecra's DSDT
 * (see docs/technical-notes.md).
 *
 * In ACPI mode, when Fn+Fx is pressed the BIOS stores the scan code of Fx in the HKCD byte
 * (0xEED00) and raises GPE 8. Windows 98 has no driver for the TOS6200 device (VALD), so
 * nothing changes the brightness. This program reads HKCD every 100 ms (a plain memory read,
 * no SMI). When it sees the code of one of its keys it clears HKCD and sets the brightness
 * with a Toshiba HCI call: input registers in the mailbox at 0xEE800 (IEAX..IEDI), write 0xB2
 * to port 0xB2 (SMI), results at 0xEE820 (OEAX..OEDI). The SMBR method in the DSDT does the
 * same. Windows 98 maps the first megabyte of the system VM at linear addresses equal to the
 * physical ones and lets Win32 programs access it and port 0xB2.
 *
 *   BRIGHT                 run in the background (single instance): Fn+F7 darker, Fn+F8 brighter,
 *                          Fn+F9 display stretch on/off (stretch.c)
 *   BRIGHT /k DN UP [ST]   the same with other keys (hex scan codes, F6 = 40)
 *   BRIGHT /q              stop the instance running in the background
 *   BRIGHT /g [file]       read the brightness; exit code = level 0..7, 255 = HCI error
 *   BRIGHT /s N [file]     set level N (0..7)
 *   BRIGHT /e [0|1] [file] read or set the display stretch; exit code = state 0/1, 255 = error
 *   BRIGHT /w file sec [c] diagnostics: log changes of HKCD, the event bytes and the mailbox
 *                          for sec seconds; does not modify BIOS memory (apart from HCI GET
 *                          calls); with c, clears HKCD after every read (shows key repeats)
 *
 * Exit codes: background mode 0 (stopped), 1 (already running), 2 (window error); /q 0, or 1
 * (not running); 253 = not a Tecra 8200 (BIOS signature), nothing was changed;
 * 254 = bad arguments.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "stretch.h"

#define HCI_GET            0xFE00u
#define HCI_SET            0xFF00u
#define HCI_LCD_BRIGHTNESS 0x2Au
#define LEVEL_SHIFT        13         /* 8 levels in bits 15..13 */
#define NLEVELS            8

#define SRAM    0xEE800u              /* OperationRegion SRAM in the DSDT, 0x1800 bytes */
#define MB(off) (*(volatile DWORD *)(SRAM + (off)))
#define MBB(off) (*(volatile BYTE *)(SRAM + (off)))
#define HKCD    MBB(0x500)

#define WNDCLASS_NAME "TecraBright"

/* No CRT: GCC may emit memset calls on its own (zeroing structures), so both live here. */
void *memset(void *d, int c, unsigned int n)
{
    BYTE *p = d;
    while (n--)
        *p++ = (BYTE)c;
    return d;
}

int memcmp(const void *a, const void *b, unsigned int n)
{
    const BYTE *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

static BYTE key_dn = 0x41, key_up = 0x42, key_st = 0x43;     /* F7, F8, F9 */
static HANDLE outf = INVALID_HANDLE_VALUE;

/* The HCI mailbox at 0xEE800 is only known for the Tecra 8200 (BIOS 1.50); on another
 * computer writing to that address could break something. BIOS signature: "TECRA8200" at
 * 0xFDFFB and "TOSHIBA" at 0xFE010 (Linux's toshiba.c checks the same place). */
static int is_tecra8200(void)
{
    return !memcmp((const void *)0xFDFFB, "TECRA8200", 9) &&
           !memcmp((const void *)0xFE010, "TOSHIBA", 7);
}

/* HCI call: returns the status (OEAX, 0 = success), the value in *res (OECX). */
static DWORD hci(DWORD fn, DWORD reg, DWORD val, DWORD *res)
{
    MB(0x00) = fn;
    MB(0x04) = reg;
    MB(0x08) = val;
    MB(0x0C) = 0;
    MB(0x10) = 0;
    MB(0x14) = 0;
    __asm__ volatile("outb %b0, $0xB2" : : "a"(0xB2) : "memory");
    if (res)
        *res = MB(0x28);
    return MB(0x20);
}

/* Level 0..7, or -1 on an HCI error. */
static int get_level(DWORD *raw)
{
    DWORD v = 0, st = hci(HCI_GET, HCI_LCD_BRIGHTNESS, 0, &v);
    if (raw)
        *raw = v;
    if (st)
        return -1;
    return (int)((v & 0xFFFF) >> LEVEL_SHIFT);
}

static DWORD set_level(int lvl)
{
    if (lvl < 0)
        lvl = 0;
    if (lvl > NLEVELS - 1)
        lvl = NLEVELS - 1;
    return hci(HCI_SET, HCI_LCD_BRIGHTNESS, (DWORD)lvl << LEVEL_SHIFT, NULL);
}

static void say(const char *fmt, ...)
{
    char b[512];
    DWORD n, w;
    va_list ap;
    va_start(ap, fmt);
    n = (DWORD)wvsprintfA(b, fmt, ap);
    va_end(ap);
    if (outf != INVALID_HANDLE_VALUE)
        WriteFile(outf, b, n, &w, NULL);
    else
        MessageBoxA(NULL, b, "Bright", MB_OK);
}

static void open_out(const char *path)
{
    if (path)
        outf = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
}

/* ---- background mode ---- */

static void step(int d)
{
    int lvl = get_level(NULL);
    if (lvl < 0)
        return;
    lvl += d;
    if (lvl >= 0 && lvl < NLEVELS)
        set_level(lvl);
}

/* The BIOS forgets the choice at power-off, so it is kept in BRIGHT.INI next to the program.
 * Without the entry (Fn+F9 never used) the BIOS SETUP value stays in force. */
static const char *ini_path(void)
{
    static char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH - 4);

    while (n && path[n - 1] != '\\')
        n--;
    lstrcpynA(path + n, "BRIGHT.INI", (int)(MAX_PATH - n));
    return path;
}

static void toggle_stretch(void)
{
    int on = stretch_get();

    if (on < 0)
        return;
    on = stretch_set(!on);
    if (on >= 0)
        WritePrivateProfileStringA("bright", "stretch", on ? "1" : "0", ini_path());
}

static void restore_stretch(void)
{
    int want = (int)GetPrivateProfileIntA("bright", "stretch", -1, ini_path());

    if (want >= 0 && stretch_get() == !want)
        stretch_set(want);
}

static void key_action(BYTE key)
{
    if (key == key_st)
        toggle_stretch();
    else
        step(key == key_up ? 1 : -1);
}

/* HKCD receives a make code (e.g. 0x41) and a break code (0xC1); the BIOS does not repeat
 * the code while the key is held. A press often lasts 80-100 ms, so with a read every 100 ms
 * the make code may already be overwritten. An action is taken on a make code, or on a break code
 * that was not preceded by a handled make code of the same key. Other codes (e.g. Fn+F5) are
 * left alone. */
static void poll_key(void)
{
    static BYTE held;
    BYTE k = HKCD, key = k & 0x7F;

    if (!k || (key != key_dn && key != key_up && key != key_st))
        return;
    HKCD = 0;
    if (k & 0x80) {
        if (held != key)
            key_action(key);
        held = 0;
    } else {
        key_action(key);
        held = key;
    }
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_TIMER:
        poll_key();
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static int resident(void)
{
    WNDCLASSA wc;
    HWND h;
    MSG msg;

    CreateMutexA(NULL, FALSE, "TecraBrightOnce");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return 1;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = WNDCLASS_NAME;
    if (!RegisterClassA(&wc))
        return 2;
    h = CreateWindowA(WNDCLASS_NAME, "Bright", 0, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    if (!h)
        return 2;
    restore_stretch();
    /* The work takes microseconds; higher priority so the keys also work during games. */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    if (!SetTimer(h, 1, 100, NULL))
        return 2;
    while (GetMessageA(&msg, NULL, 0, 0) > 0)
        DispatchMessageA(&msg);
    return 0;
}

/* ---- diagnostics ---- */

static void watch(DWORD secs, int clr)
{
    DWORD t0 = GetTickCount(), t, raw = 0, due = 0, ie0, ie1, nmb = 0, i;
    BYTE hk, gp[8], b;
    int lvl;

    lvl = get_level(&raw);
    say("start: HKCD %02x, level %d, OECX %08lx, OEAX %08lx\r\n", HKCD, lvl, raw, MB(0x20));
    hk = HKCD;
    for (i = 0; i < 8; i++)
        gp[i] = MBB(0x400 + i);
    ie0 = MB(0x00);
    ie1 = MB(0x04);
    for (;;) {
        Sleep(1);
        t = GetTickCount() - t0;
        if (t >= secs * 1000)
            break;
        b = HKCD;
        if (b != hk) {
            say("%6lu HKCD %02x -> %02x\r\n", t, hk, b);
            hk = b;
            due = t + 300;
        }
        if (clr && b) {
            HKCD = 0;
            hk = 0;
        }
        for (i = 0; i < 8; i++) {
            b = MBB(0x400 + i);
            if (b != gp[i]) {
                say("%6lu GP+%lu %02x -> %02x\r\n", t, i, gp[i], b);
                gp[i] = b;
            }
        }
        if (MB(0x00) != ie0 || MB(0x04) != ie1) {
            ie0 = MB(0x00);
            ie1 = MB(0x04);
            if (nmb++ < 50)
                say("%6lu mailbox IEAX %08lx IEBX %08lx IECX %08lx OEAX %08lx OECX %08lx\r\n", t,
                    ie0, ie1, MB(0x08), MB(0x20), MB(0x28));
        }
        if (due && t >= due) {
            due = 0;
            lvl = get_level(&raw);
            say("%6lu level %d, OECX %08lx\r\n", t, lvl, raw);
            ie0 = MB(0x00);
            ie1 = MB(0x04);
        }
    }
    lvl = get_level(&raw);
    say("end: HKCD %02x, level %d, OECX %08lx, mailbox changes by ACPI %lu\r\n", HKCD, lvl, raw,
        nmb);
}

/* ---- command line ---- */

static char *next_arg(char **p)
{
    char *s = *p, *r;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return NULL;
    r = s;
    while (*s && *s != ' ' && *s != '\t')
        s++;
    if (*s)
        *s++ = 0;
    *p = s;
    return r;
}

static DWORD num(const char *s, int base)
{
    DWORD v = 0, d;
    for (;; s++) {
        if (*s >= '0' && *s <= '9')
            d = (DWORD)(*s - '0');
        else if (base == 16 && (*s | 0x20) >= 'a' && (*s | 0x20) <= 'f')
            d = (DWORD)((*s | 0x20) - 'a' + 10);
        else
            return v;
        v = v * (DWORD)base + d;
    }
}

void WinMainCRTStartup(void)
{
    static char cmd[512];
    char *p = cmd, *a, *b;
    int code = 0, lvl;
    DWORD raw, st;
    HWND h;

    lstrcpynA(cmd, GetCommandLineA(), sizeof cmd);
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            ;
        if (*p)
            p++;
    } else
        while (*p && *p != ' ' && *p != '\t')
            p++;

    a = next_arg(&p);
    if (!is_tecra8200()) {
        if (!a || (a[1] | 0x20) != 'q')
            MessageBoxA(NULL, "This is not a Toshiba Tecra 8200.", "Bright", MB_OK | MB_ICONSTOP);
        ExitProcess(253);
    }
    if (a && (a[0] == '/' || a[0] == '-'))
        switch (a[1] | 0x20) {
        case 'q':
            h = FindWindowA(WNDCLASS_NAME, NULL);
            if (h)
                PostMessageA(h, WM_CLOSE, 0, 0);
            code = h ? 0 : 1;
            goto end;
        case 'g':
            open_out(next_arg(&p));
            lvl = get_level(&raw);
            say("level %d of %d (OECX %08lx, OEAX %08lx)\r\n", lvl, NLEVELS, raw, MB(0x20));
            code = lvl < 0 ? 255 : lvl;
            goto end;
        case 's':
            b = next_arg(&p);
            open_out(next_arg(&p));
            if (!b) {
                code = 254;
                goto end;
            }
            st = set_level((int)num(b, 10));
            lvl = get_level(&raw);
            say("set %lu: status %08lx, now level %d (OECX %08lx)\r\n", num(b, 10), st, lvl, raw);
            code = st ? 255 : 0;
            goto end;
        case 'e':
            b = next_arg(&p);
            if (b && (*b == '0' || *b == '1') && !b[1]) {
                open_out(next_arg(&p));
                lvl = stretch_set(*b - '0');
            } else {
                open_out(b);
                lvl = stretch_get();
            }
            say("display stretch: %s\r\n", lvl < 0 ? "error" : lvl ? "on" : "off");
            code = lvl < 0 ? 255 : lvl;
            goto end;
        case 'w':
            open_out(next_arg(&p));
            b = next_arg(&p);
            a = next_arg(&p);
            watch(b ? num(b, 10) : 30, a && (a[0] | 0x20) == 'c');
            goto end;
        case 'k':
            a = next_arg(&p);
            b = next_arg(&p);
            if (!a || !b) {
                code = 254;
                goto end;
            }
            key_dn = (BYTE)num(a, 16);
            key_up = (BYTE)num(b, 16);
            a = next_arg(&p);
            if (a)
                key_st = (BYTE)num(a, 16);
            break;
        default:
            code = 254;
            goto end;
        }
    code = resident();
end:
    if (outf != INVALID_HANDLE_VALUE)
        CloseHandle(outf);
    ExitProcess((UINT)code);
}
