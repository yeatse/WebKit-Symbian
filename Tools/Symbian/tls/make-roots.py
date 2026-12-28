#!/usr/bin/env python3
"""make-roots.py BUNDLE.pem OUT.c: Mozilla's CA bundle as a table that is searched by subject."""
import base64
import re
import sys


def element(data, at):
    """The bounds of the DER element at this offset: start, content, end."""
    length, content = data[at + 1], at + 2
    if length & 0x80:
        size = length & 0x7F
        length, content = int.from_bytes(data[content:content + size], "big"), content + size
    return at, content, content + length


def subject(certificate):
    at = element(certificate, element(certificate, 0)[1])[1]
    if certificate[at] == 0xA0:  # version
        at = element(certificate, at)[2]
    for _ in range(4):  # serial number, signature, issuer, validity
        at = element(certificate, at)[2]
    start, _, end = element(certificate, at)
    return start, end - start


text = open(sys.argv[1]).read()
roots = [base64.b64decode(body) for body in re.findall(r"-----BEGIN CERTIFICATE-----(.*?)-----END", text, re.S)]
assert len(roots) > 100
data, table = bytearray(), []
for root in roots:
    table.append((len(data), len(root), *subject(root)))
    data += root
with open(sys.argv[2], "w") as out:
    out.write('#include "roots.h"\n#include <string.h>\n\nstatic const uint8_t data[] = {\n')
    for i in range(0, len(data), 24):
        out.write(",".join(map(str, data[i:i + 24])) + ",\n")
    out.write("};\nstatic const struct { uint32_t at; uint16_t size, subject, subject_size; } table[] = {\n")
    out.writelines("{%d,%d,%d,%d},\n" % row for row in table)
    out.write("""};

const uint8_t *tls_builtin_root(const uint8_t *subject, size_t subject_size, unsigned *position, size_t *size)
{
    unsigned i;
    for (i = *position; i < sizeof(table) / sizeof(*table); ++i) {
        const uint8_t *root = data + table[i].at;
        if (table[i].subject_size == subject_size && !memcmp(root + table[i].subject, subject, subject_size)) {
            *position = i + 1;
            *size = table[i].size;
            return root;
        }
    }
    *position = i;
    return NULL;
}
""")
print(len(roots), "roots,", len(data), "bytes")
