// dllpart<PART>.dll: PAD_BYTES of read-only code plus one export, which also
// calls the export of dllpart<PART - 1>.dll, imported statically.
#define DLLPROBE_STRING2(x) #x
#define DLLPROBE_STRING(x) DLLPROBE_STRING2(x)
#define DLLPROBE_JOIN2(a, b) a##b
#define DLLPROBE_JOIN(a, b) DLLPROBE_JOIN2(a, b)

__asm__(".section .rodata.dllprobe_pad,\"a\",%progbits\n"
        ".balign 4\n"
        "dllprobe_pad:\n"
        ".word 0x600d600d\n"
        ".incbin \"" PAD_FILE "\", 0, " DLLPROBE_STRING(PAD_BYTES) " - 8\n"
        ".word 0x0e0d0e0d\n"
        ".text\n");

extern "C" const unsigned dllprobe_pad[];

#if PART > 0
extern "C" unsigned DLLPROBE_JOIN(DllPartValue, PREVIOUS)();
#endif

// The number of parts below and including this one whose first and last
// words read back right.
extern "C" unsigned DLLPROBE_JOIN(DllPartValue, PART)()
{
    unsigned value = dllprobe_pad[0] == 0x600d600du && dllprobe_pad[PAD_BYTES / 4 - 1] == 0x0e0d0e0du;
#if PART > 0
    value += DLLPROBE_JOIN(DllPartValue, PREVIOUS)();
#endif
    return value;
}
