// SPDX-License-Identifier: MIT
// Minimal PID 1 for the isolated Linux smoke test.
.text
.global _start
_start:
 mov x8, #172
 svc 0
 cmp x0, #1
 b.ne fail
 sub sp, sp, #512
 mov x0, sp
 mov x8, #160
 svc 0
 cbnz x0, fail
 mov x0, #1
 adr x1, label
 mov x2, #label_size
 mov x8, #64
 svc 0
 mov x0, #1
 add x1, sp, #130
 mov x2, #15
 mov x8, #64
 svc 0
 mov x0, #1
 adr x1, newline
 mov x2, #1
 mov x8, #64
 svc 0
 mov x0, #0xdead
 movk x0, #0xfee1, lsl #16
 mov x1, #0x1969
 movk x1, #0x2812, lsl #16
 mov x2, #0xfedc
 movk x2, #0x4321, lsl #16
 mov x3, #0
 mov x8, #142
 svc 0
fail: b fail
label: .ascii "Linux VM PID 1 release="
.equ label_size, . - label
newline: .ascii "\n"
