// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/DenormalArm.h — flush-to-zero / denormals-are-zero for the audio callback (the desktop
// replacement for the 7.1 host's scoped no-denormals guard and the Bela's one-time FPCR arm). Freeverb's own
// undenormalise macro is compiled out and relies on this; called at the top of EVERY callback,
// since RtAudio makes no promise about the thread's FP state. Idempotent and cheap.

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
 #include <xmmintrin.h>
 inline void armFlushToZero() noexcept { _mm_setcsr (_mm_getcsr() | 0x8040u); }   // FZ | DAZ
#elif defined(__aarch64__)
 inline void armFlushToZero() noexcept
 {
     unsigned long long v;
     __asm__ volatile ("mrs %0, fpcr" : "=r" (v));
     v |= (1ull << 24);   // FZ
     __asm__ volatile ("msr fpcr, %0" : : "r" (v));
 }
#elif defined(_M_ARM64)
 #include <intrin.h>
 inline void armFlushToZero() noexcept { _WriteStatusReg (ARM64_FPCR, _ReadStatusReg (ARM64_FPCR) | (1ull << 24)); }
#else
 inline void armFlushToZero() noexcept {}
#endif
