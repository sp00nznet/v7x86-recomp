/* v7.h - what lifted V7/x86 code needs from the host beyond recomp_types.h. */
#pragma once
#include <setjmp.h>
#include <stdint.h>

/* The host jmp_buf paired with a guest jmp_buf (by its guest address). */
jmp_buf *v7_jb(uint32_t guest_buf);
/* The guest's longjmp: restores the registers its setjmp saved and jumps to
 * the host setjmp in the frame that called it. Never returns. */
void v7_longjmp(void);
void v7_unlifted(uint32_t va);

/* `call _setjmp`: the guest setjmp runs as lifted (it fills the guest buffer),
 * and a host setjmp in this, the caller's, frame is where longjmp lands. */
#define V7_SETJMP(f) do { uint32_t _jb = MEM32(esp); \
    if (setjmp(*v7_jb(_jb))) { RECOMP_REGS_IN(); } else { RECOMP_CALL(f); } } while (0)
#define V7_LONGJMP(f) do { RECOMP_REGS_OUT(); v7_longjmp(); } while (0)
