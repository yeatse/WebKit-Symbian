// The entry of a program that takes nothing from the SDK's runtime, whose
// libraries a process with TCB cannot load.
.syntax unified
.arch armv6
.arm
.section .text.startup, "ax", %progbits
.global _E32Startup
.type _E32Startup, %function
_E32Startup:
  .word 0xe31f0000 // EKA2 entry version marker: tst pc, #0
  cmp r4, #1
  b .Lstart
  .word 0          // Loader-owned code segment ID, entry + 12
.Lstart:
  mov r0, r4       // The reason; the creation information is on the stack.
  mov r1, sp
  bic sp, sp, #7
  bl SetupStart
.size _E32Startup, . - _E32Startup
.section .rodata.symbian_exception, "a", %progbits
.balign 4
.global Symbian$$CPP$$Exception$$Descriptor
.type Symbian$$CPP$$Exception$$Descriptor, %object
Symbian$$CPP$$Exception$$Descriptor:
  .word 0, 0, 0, 0 // No unwind tables: nothing here can leave.
.section .note.GNU-stack, "", %progbits
