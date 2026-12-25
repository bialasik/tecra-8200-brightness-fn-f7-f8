/*
 * LCD display stretch: whether modes smaller than the 1024x768 panel fill it or are shown
 * centered at their own size. Independent of the brightness code; bright.c only calls it.
 *
 * The Trident video BIOS of the Tecra 8200 (1.60) has a function for this (found by reading the
 * BIOS, see docs/technical-notes.md):
 *
 *   INT 10h  AX = 120Ch, BL = 14h
 *            BH = 0  read
 *            BH = 1  set, CL bit 0 = 1 stretch, 0 center
 *   returns  AX = 0, CL bit 0 = current state
 *
 * It reprograms the panel timing for the current mode at once and keeps the choice in bit 0 of
 * graphics register 5Dh, which the BIOS also checks at every later mode set. The BIOS SETUP
 * item only provides the value at power-on.
 *
 * A Win32 program cannot issue INT 10h itself. DPMI function 0300h (simulate real mode
 * interrupt) runs it in the system VM, where the display driver's own INT 10h calls run too.
 * Windows 98 offers DPMI to Win32 code through VxDCall 002A0029h (VWIN32 Int31Dispatch).
 * KERNEL32 exports VxDCall only by ordinal and GetProcAddress refuses KERNEL32 ordinals, so
 * the addresses are read from the export table.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "stretch.h"

#define ORD_VXDCALL0      1
#define ORD_GETPWIN16LOCK 93
#define ORD_ENTERSYSLEVEL 97
#define ORD_LEAVESYSLEVEL 98

#define FN_STRETCH 0x120Cu
#define BL_TRIDENT 0x14u

/* DPMI real mode register structure, 50 bytes. SS:SP = 0: the host supplies the stack. */
typedef struct {
    DWORD edi, esi, ebp, zero, ebx, edx, ecx, eax;
    WORD flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed)) RMREGS;

static void *kernel_ordinal(DWORD ord)
{
    BYTE *b = (BYTE *)GetModuleHandleA("KERNEL32.DLL");
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    IMAGE_EXPORT_DIRECTORY *e = (IMAGE_EXPORT_DIRECTORY *)(b + dd->VirtualAddress);
    DWORD i = ord - e->Base, rva;

    if (i >= e->NumberOfFunctions)
        return NULL;
    rva = ((DWORD *)(b + e->AddressOfFunctions))[i];
    return rva ? b + rva : NULL;
}

/* INT 10h in the system VM. The structure is passed as a 16:16 pointer because the DPMI host
 * may use only the low half of EDI. */
static void int10(void *vxdcall, DWORD (WINAPI *map)(void *), void (WINAPI *unmap)(DWORD),
                  RMREGS *r)
{
    DWORD p = map(r), sel = p >> 16, off = p & 0xFFFF, bx = 0x0010;

    if (!p)
        return;
    __asm__ volatile("pushl %%ebp\n\t"
                     "pushl %%es\n\t"
                     "movw %w[sel], %%es\n\t"
                     "pushl $0\n\t"               /* ECX: no stack words to copy */
                     "pushl $0x0300\n\t"          /* EAX: simulate real mode interrupt */
                     "pushl $0x002A0029\n\t"
                     "call *%[fn]\n\t"
                     "popl %%es\n\t"
                     "popl %%ebp"
                     : [fn] "+a"(vxdcall), "+b"(bx), [sel] "+d"(sel), "+D"(off)
                     :
                     : "ecx", "esi", "memory", "cc");
    unmap(p);
}

static int call(DWORD bh, DWORD cl)
{
    static RMREGS r;
    static const RMREGS none;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    void *vxdcall, *lock = NULL;
    DWORD (WINAPI *map)(void *) = (void *)GetProcAddress(k, "MapLS");
    void (WINAPI *unmap)(DWORD) = (void *)GetProcAddress(k, "UnMapLS");
    void (WINAPI *getlock)(void **);
    void (WINAPI *enter)(void *), (WINAPI *leave)(void *);

    if (GetVersion() < 0x80000000u || !map || !unmap)       /* Windows 9x only */
        return -1;
    vxdcall = kernel_ordinal(ORD_VXDCALL0);
    getlock = kernel_ordinal(ORD_GETPWIN16LOCK);
    enter = kernel_ordinal(ORD_ENTERSYSLEVEL);
    leave = kernel_ordinal(ORD_LEAVESYSLEVEL);
    if (!vxdcall || !getlock || !enter || !leave)
        return -1;
    getlock(&lock);
    if (!lock)
        return -1;

    r = none;
    r.eax = FN_STRETCH;
    r.ebx = bh << 8 | BL_TRIDENT;
    r.ecx = cl;
    /* The display driver and DirectDraw touch the VGA registers under the Win16 lock. */
    enter(lock);
    int10(vxdcall, map, unmap, &r);
    leave(lock);
    return (r.eax & 0xFFFF) ? -1 : (int)(r.ecx & 1);
}

int stretch_get(void)
{
    return call(0, 0);
}

int stretch_set(int on)
{
    return call(1, on ? 1 : 0);
}
