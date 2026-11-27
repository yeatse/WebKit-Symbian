#!/usr/bin/env python3
"""Plans the browser's split into an EXE and DLLs for split-link.py.

Reads the monolithic link command, links it once with a map to find the
archive members it really uses and their code size, then packs the members
into DLLs below a code budget, lower-level archives first. Objects compiled
with exceptions stay in the EXE, whose linker script keeps unwind tables.
"""

import argparse
import json
import os
import re
import shlex
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
split_link = __import__('split-link')

# Lower ranks become lower DLLs; a lower DLL owns symbols it shares upward.
RANKS = [
    (r'libsymbian_guest_runtime', 0),
    (r'libsymbian_portable_|libmbed|libicu|libz|libpng|libjpeg|libbrotli|libwoff2|'
     r'libwebp|libpsl|libsqlite|libnghttp2|libcurl|libxml2|libxslt|libexslt|'
     r'libfontconfig|libharfbuzz', 1),
    (r'libbmalloc|libWTF', 2),
    (r'libJavaScriptCore', 3),
    (r'libPAL|libANGLE|libGLESv2|libSymbianEGLBridge|libSkia', 4),
    (r'libWebCore', 5),
    (r'libWebKitLegacy', 6),
]
# Runtime members every image needs for itself: its own constructors and
# compiler helpers. The heap, threads and the C++ library are shared.
PER_IMAGE = re.compile(
    r'^(lifecycle|sdk_lifecycle|pure_virtual)\.cc\.obj$|'
    r'^(?!arm_fiber_context)[a-z0-9_]+\.S\.obj$|'
    r'^(floatundisf|floatdisf|divsf3|dnan2|dnorm2|dunder|funder|fnorm2|fnan2|'
    r'divmoddi4|udivmoddi4|muldi3|ashldi3|lshrdi3|clzsi2|muldc3|divdc3)\.c\.obj$')
CODE_SECTIONS = {'.text', '.rodata', '.ARM.extab', '.ARM.exidx', '.plt', '.got'}
UNWIND = {'__gxx_personality_v0', '__aeabi_unwind_cpp_pr0', '__aeabi_unwind_cpp_pr1',
          '__aeabi_unwind_cpp_pr2'}


def rank(path):
    name = os.path.basename(path)
    for pattern, value in RANKS:
        if re.match(pattern, name):
            return value
    return 1


def read_archive(path):
    """Yields (name, bytes or None, member path) for a regular or thin archive."""
    with open(path, 'rb') as f:
        data = f.read()
    thin = data.startswith(b'!<thin>\n')
    if not thin and not data.startswith(b'!<arch>\n'):
        raise SystemExit(f'{path}: not an archive')
    names = b''
    p = 8
    while p + 60 <= len(data):
        header = data[p:p + 60]
        raw = header[:16].decode().rstrip()
        size = int(header[48:58].decode().strip())
        body = p + 60
        special = raw in ('/', '//', '/SYM64/', '__.SYMDEF', '__.SYMDEF SORTED')
        if raw == '//':
            names = data[body:body + size]
        elif not special:
            if raw.startswith('/') and raw[1:].isdigit():
                start = int(raw[1:])
                name = names[start:names.index(b'\n', start)].decode().rstrip('/')
            else:
                name = raw.rstrip('/')
            if thin:
                yield name, None, os.path.normpath(os.path.join(os.path.dirname(path), name))
            else:
                yield name, data[body:body + size], None
        # A thin archive stores only the symbol and name tables inline.
        p = body if thin and not special else body + size + (size & 1)


def parse_map(path):
    """Returns {input file key: code bytes} for input sections in the map."""
    sizes = {}
    out = None
    line_re = re.compile(r'^\s*[0-9a-f]+\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s(.*)$')
    with open(path) as f:
        next(f)
        for line in f:
            m = line_re.match(line)
            if not m:
                continue
            size, rest = int(m.group(1), 16), m.group(2)
            if not rest.startswith(' '):
                out = rest.strip()
                continue
            item = rest.strip()
            if out not in CODE_SECTIONS or ':(' not in item:
                continue
            key = item[:item.rindex(':(')]
            sizes[key] = sizes.get(key, 0) + size
    return sizes


def references_unwind(path):
    elf = split_link.Elf(path)
    return any(s['shndx'] == 0 and s['name'] in UNWIND
               for s in elf.symbols(split_link.SHT_SYMTAB))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--link-commands', required=True,
                        help='ninja -t commands output holding the browser link')
    parser.add_argument('--directory', required=True, help='directory the link ran in')
    parser.add_argument('--rewrite', action='append', default=[], metavar='FROM=TO')
    parser.add_argument('--sdk', required=True)
    parser.add_argument('--native', help='symbian-native, default from the SDK')
    parser.add_argument('--work', required=True)
    parser.add_argument('--budget-mib', type=float, default=10.0)
    parser.add_argument('--name', default='wk')
    parser.add_argument('--uid3-base', default='0xE1A5C400')
    parser.add_argument('--exe-uid3', default='0xE1A5C3B0')
    parser.add_argument('--output', required=True)
    args = parser.parse_args()

    line = next(l for l in open(args.link_commands) if 'ld.lld' in l)
    for item in args.rewrite:
        old, new = item.split('=', 1)
        line = line.replace(old, new)
    tokens = shlex.split(line)
    start = next(i for i, t in enumerate(tokens) if t.endswith('ld.lld'))
    end = tokens.index('&&', start)
    command = tokens[start:end]
    os.makedirs(args.work, exist_ok=True)
    work = os.path.abspath(args.work)
    absolute = lambda p: p if os.path.isabs(p) else os.path.normpath(os.path.join(args.directory, p))

    objects, archives, libraries, script = [], [], [], None
    i = 1
    while i < len(command):
        t = command[i]
        if t == '-T':
            script = absolute(command[i + 1])
            i += 2
            continue
        if t == '-o':
            i += 2
            continue
        if t.startswith('-'):
            if t in ('-m', '-z'):
                i += 1
            i += 1
            continue
        if t.endswith('.dso'):
            if absolute(t) not in libraries:
                libraries.append(absolute(t))
        elif t.endswith('.a'):
            archives.append(absolute(t))
        else:
            objects.append(absolute(t))
        i += 1

    mono_map = os.path.join(work, 'mono.map')
    mono = command[:]
    mono[mono.index('-o') + 1] = os.path.join(work, 'mono.elf')
    mono = [os.path.join(args.sdk, 'bin', 'ld.lld') if t.endswith('ld.lld') else t for t in mono]
    subprocess.run(mono + [f'-Map={mono_map}'], cwd=args.directory, check=True)
    sizes = parse_map(mono_map)

    extract = os.path.join(work, 'members')
    os.makedirs(extract, exist_ok=True)
    members = []  # (rank, order, path, size, archive name, member name)
    order = 0
    for archive in archives:
        if not os.path.exists(archive):
            continue
        seen = {}
        for name, body, path in read_archive(archive):
            key = f'{archive}({name})'
            alt = f'{archive}({os.path.basename(name)})'
            size = sizes.get(key, sizes.get(alt))
            if size is None:
                continue
            if path is None:
                seen[name] = seen.get(name, 0) + 1
                folder = os.path.join(extract, os.path.basename(archive))
                os.makedirs(folder, exist_ok=True)
                path = os.path.join(folder, f'{seen[name]}-{os.path.basename(name)}')
                with open(path, 'wb') as f:
                    f.write(body)
            members.append((rank(archive), order, path, size, os.path.basename(archive),
                            os.path.basename(name)))
            order += 1

    exe_objects = list(objects)
    per_image, shared_runtime, packable = [], [], []
    for m in members:
        if m[4].startswith('libsymbian_guest_runtime'):
            (per_image if PER_IMAGE.match(m[5]) else shared_runtime).append(m)
        elif references_unwind(m[2]):
            exe_objects.append(m[2])
        else:
            packable.append(m)
    packable.sort()

    budget = int(args.budget_mib * 1048576)
    startup = os.path.join(work, 'dll_startup.S.obj')
    subprocess.run([os.path.join(args.sdk, 'bin', 'clang++'), '--target=armv6-none-eabi', '-marm',
                    '-march=armv6', '-c', os.path.join(args.sdk, 'cmake', 'dll_startup.S'),
                    '-o', startup], check=True)
    dlls = [[m[2] for m in shared_runtime]]
    used = sum(m[3] for m in shared_runtime)
    for m in packable:
        if used + m[3] > budget and dlls[-1]:
            dlls.append([])
            used = 0
        dlls[-1].append(m[2])
        used += m[3]

    per_image_paths = [m[2] for m in per_image]
    base = int(args.uid3_base, 16)
    modules = []
    for n, objs in enumerate(dlls):
        modules.append({'name': f'{args.name}{n}', 'uid3': hex(base + n),
                        'objects': [startup] + objs + per_image_paths,
                        'link_flags': ['--icf=all']})
    exe_flags = ['--icf=all', '--pic-veneer']
    exe_flags += [t for t in command if t.startswith('--undefined=')]
    modules.append({'name': 'browser', 'kind': 'exe', 'uid3': args.exe_uid3,
                    'objects': exe_objects + per_image_paths, 'script': script,
                    'link_flags': exe_flags})
    spec = {'sdk': args.sdk, 'system_libraries': libraries, 'modules': modules}
    if args.native:
        spec['native'] = args.native
    with open(args.output, 'w') as f:
        json.dump(spec, f, indent=1)
    size_of = {m[2]: m[3] for m in members}
    for m in modules:
        total = sum(size_of.get(o, 0) for o in m['objects'])
        print(f"plan: {m['name']}: {len(m['objects'])} objects, {total / 1048576:.2f} MiB code")
    print(f'plan: {len(exe_objects) - len(objects)} unwinding archive members stay in the EXE')


if __name__ == '__main__':
    main()
