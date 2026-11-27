// A DLL whose code section is PAD_BYTES of read-only data plus one export.
#define DLLPROBE_STRING2(x) #x
#define DLLPROBE_STRING(x) DLLPROBE_STRING2(x)

__asm__(".section .rodata.dllprobe_pad,\"a\",%progbits\n"
        ".balign 4\n"
        "dllprobe_pad:\n"
        ".word 0x600d600d\n"
        ".incbin \"" PAD_FILE "\", 0, " DLLPROBE_STRING(PAD_BYTES) " - 8\n"
        ".word 0x0e0d0e0d\n"
        ".text\n");

extern "C" const unsigned dllprobe_pad[];

// Reads the first and last word, so the whole section has to be mapped.
extern "C" unsigned DllProbeValue()
{
    return dllprobe_pad[0] ^ dllprobe_pad[PAD_BYTES / 4 - 1];
}
