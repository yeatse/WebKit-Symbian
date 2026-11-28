// A DLL of CODE_BYTES of read-only code, optionally DATA_BYTES of initialised
// data and RELOC_WORDS absolute pointers (one code relocation each) within
// the code. Its one export checks that all of it loaded.
#define LIMIT_STRING2(x) #x
#define LIMIT_STRING(x) LIMIT_STRING2(x)

__asm__(".section .rodata.limit_code,\"a\",%progbits\n"
        ".balign 4\n"
        "limit_code:\n"
        ".word 0x600d600d\n"
        ".incbin \"" PAD_FILE "\", 0, " LIMIT_STRING(CODE_BYTES - RELOC_WORDS * 4) " - 8\n"
        ".word 0x0e0d0e0d\n"
#if RELOC_WORDS
        "limit_relocs:\n"
        ".rept " LIMIT_STRING(RELOC_WORDS) "\n"
        ".word limit_code\n"
        ".endr\n"
#endif
#if DATA_BYTES
        ".section .data.limit_data,\"aw\",%progbits\n"
        ".balign 4\n"
        "limit_data:\n"
        ".word 0xda7a600d\n"
        ".incbin \"" PAD_FILE "\", 0, " LIMIT_STRING(DATA_BYTES) " - 8\n"
        ".word 0xda7a0e0d\n"
#endif
        ".text\n");

extern "C" const unsigned limit_code[];
extern "C" const unsigned* const limit_relocs[];
extern "C" const unsigned limit_data[];

// Bit 0: code, bit 1: relocated pointers, bit 2: data; 7 is a pass. Reads a
// word of every page, so that a paged image faults all of its code in.
extern "C" unsigned LimitCheck()
{
    const unsigned words = (CODE_BYTES - RELOC_WORDS * 4) / 4;
    volatile unsigned sum = 0;
    for (unsigned word = 0; word < words; word += 1024)
        sum += limit_code[word];
    unsigned value = limit_code[0] == 0x600d600du && limit_code[words - 1] == 0x0e0d0e0du;
#if RELOC_WORDS
    value |= (limit_relocs[0] == limit_code && limit_relocs[RELOC_WORDS - 1] == limit_code) << 1;
#else
    value |= 2;
#endif
#if DATA_BYTES
    value |= (limit_data[0] == 0xda7a600du && limit_data[DATA_BYTES / 4 - 1] == 0xda7a0e0du) << 2;
#else
    value |= 4;
#endif
    return value;
}
