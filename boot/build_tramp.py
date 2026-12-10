#!/usr/bin/env python3
"""Build the entry trampoline for the tethered boot: a small ARM stub for free SRAM (0x100D00) that puts the CPU
in the state the preloader's entry expects and then branches to it (0x201000).

Whatever loads the patched preloader into SRAM (a BROM-level exploit; not part of this project) runs with caches
and the MMU set up its own way: written through a write-back D-cache, the image can still sit in dirty lines, and
the I-cache can hold stale ones.  Jumping straight to 0x201000 hung the Link in the preloader's first
instructions.  The stub: interrupts off, SVC mode; clean+invalidate the whole D-cache by set/way; invalidate the
I-cache, branch predictor and TLB; MMU and caches off; branch to 0x201000.  With it the Link boots (2026-12-09).

Usage:  build_tramp.py [OUT]     (default: tramp.bin beside this script)
"""
import os
import sys
from keystone import Ks, KS_ARCH_ARM, KS_MODE_ARM

TRAMP_ADDR = 0x00100D00    # free SRAM in BROM's region 1 (a loader's own code may sit just below)
PL_ENTRY   = 0x00201000

SRC = f"""
        .arm
        /* interrupts off, secure SVC mode */
        cpsid   aif
        mrs     r0, cpsr
        bic     r0, r0, #0x1f
        orr     r0, r0, #0x13
        msr     cpsr_c, r0

        /* ---- v7_flush_dcache_all: clean+invalidate entire data/unified cache by set/way ---- */
        dmb
        mrc     p15, 1, r0, c0, c0, 1      /* CLIDR */
        mov     r3, r0, lsr #23
        ands    r3, r3, #(7 << 1)          /* r3 = LoC * 2 */
        beq     finished
        mov     r10, #0                    /* r10 = cache level << 1 */
loop1:
        add     r2, r10, r10, lsr #1       /* r2 = level * 3 */
        mov     r1, r0, lsr r2             /* r1 = cache type bits for this level */
        and     r1, r1, #7
        cmp     r1, #2
        blt     skip                       /* no cache (or icache only) at this level */
        mcr     p15, 2, r10, c0, c0, 0     /* CSSELR = level */
        isb
        mrc     p15, 1, r1, c0, c0, 0      /* CCSIDR */
        and     r2, r1, #7
        add     r2, r2, #4                 /* r2 = log2(line length in bytes) */
        movw    r4, #0x3ff
        ands    r4, r4, r1, lsr #3         /* r4 = number of ways - 1 */
        clz     r5, r4                     /* r5 = way field shift */
        movw    r7, #0x7fff
        ands    r7, r7, r1, lsr #13        /* r7 = number of sets - 1 */
loop2:
        mov     r9, r4                     /* r9 = way */
loop3:
        orr     r11, r10, r9, lsl r5       /* level | way<<shift */
        orr     r11, r11, r7, lsl r2       /* | set<<log2(line) */
        mcr     p15, 0, r11, c7, c14, 2    /* DCCISW: clean+invalidate by set/way */
        subs    r9, r9, #1
        bge     loop3
        subs    r7, r7, #1
        bge     loop2
skip:
        add     r10, r10, #2
        cmp     r3, r10
        bgt     loop1
finished:
        mov     r10, #0
        mcr     p15, 2, r10, c0, c0, 0     /* CSSELR = 0 */
        dsb
        isb

        /* invalidate I-cache, branch predictor, TLBs */
        mov     r0, #0
        mcr     p15, 0, r0, c7, c5, 0      /* ICIALLU */
        mcr     p15, 0, r0, c7, c5, 6      /* BPIALL */
        mcr     p15, 0, r0, c8, c7, 0      /* TLBIALL */
        dsb
        isb

        /* disable MMU + D-cache + I-cache + alignment */
        mrc     p15, 0, r0, c1, c0, 0
        bic     r0, r0, #0x1               /* M */
        bic     r0, r0, #0x4               /* C */
        bic     r0, r0, #0x1000            /* I */
        bic     r0, r0, #0x2               /* A */
        mcr     p15, 0, r0, c1, c0, 0
        dsb
        isb

        /* into the preloader entry (ARM) */
        movw    r0, #{PL_ENTRY & 0xffff}
        movt    r0, #{(PL_ENTRY >> 16) & 0xffff}
        bx      r0
"""

def main():
    dst = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tramp.bin')
    ks = Ks(KS_ARCH_ARM, KS_MODE_ARM)
    enc, _ = ks.asm(SRC, TRAMP_ADDR)
    blob = bytes(enc)
    open(dst, 'wb').write(blob)
    print(f'wrote {dst}: {len(blob)} bytes, load/run at {TRAMP_ADDR:#x}, branches to {PL_ENTRY:#x}')

if __name__ == '__main__':
    main()
