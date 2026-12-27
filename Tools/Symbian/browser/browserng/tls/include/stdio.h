#ifndef TLS_STDIO_H
#define TLS_STDIO_H
#include <stddef.h>
typedef struct tls_file FILE;
int snprintf(char *, size_t, const char *, ...);
int printf(const char *, ...);
#endif
