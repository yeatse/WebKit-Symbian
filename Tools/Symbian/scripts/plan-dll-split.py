#!/usr/bin/env python3
"""Plans the browser's split into an EXE and DLLs for split-link.py.

Reads the monolithic link command, links it once with a map to find the
archive members it really uses and their code size, then packs the members
into DLLs below a code budget, lower-level archives first. Every image keeps
its unwind tables and its own leave personality and exception descriptor.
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
# EXE objects every image needs: extab reaches the personality through PREL31.
UNWIND_OBJECTS = re.compile(r'^(native_leave_personality\.(S|cc)|exception_descriptor\.S)\.obj$')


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


def symbol_sets(path):
    """Returns (strong definitions, weak definitions, references) of an object."""
    strong, weak, undefined = set(), set(), set()
    for s in split_link.Elf(path).symbols(split_link.SHT_SYMTAB):
        if s['bind'] not in (split_link.STB_GLOBAL, split_link.STB_WEAK) or not s['name']:
            continue
        if s['shndx'] == 0:
            undefined.add(s['name'])
        else:
            (weak if s['bind'] == split_link.STB_WEAK else strong).add(s['name'])
    return strong, weak, undefined


def code_size(path):
    return sum(s['size'] for s in split_link.Elf(path).sections
               if s['flags'] & 2 and not s['flags'] & 1 and s['type'] in (1, 8, 0x70000001))


def close_members(members, extra_objects):
    """Marks the members that define symbols the selected objects reference.

    The monolithic map misses members whose users its --gc-sections dropped;
    the split links keep more code alive, so resolve like an archive search."""
    info = {m['path']: symbol_sets(m['path']) for m in members}
    providers = {}
    for m in members:
        strong, weak, _ = info[m['path']]
        for symbol in strong:
            if symbol not in providers or providers[symbol][1]:
                providers[symbol] = (m, False)
        for symbol in weak:
            providers.setdefault(symbol, (m, True))
    defined, pending = set(), ['SymbianRuntimeDllEntry']
    for path in extra_objects:
        strong, weak, undefined = symbol_sets(path)
        defined |= strong | weak
        pending += undefined
    for m in members:
        if m['used']:
            strong, weak, undefined = info[m['path']]
            defined |= strong | weak
            pending += undefined
    added = 0
    while pending:
        symbol = pending.pop()
        if symbol in defined or symbol not in providers:
            continue
        m = providers[symbol][0]
        if m['used']:
            continue
        m['used'] = True
        m['size'] = code_size(m['path'])
        added += 1
        strong, weak, undefined = info[m['path']]
        defined |= strong | weak
        pending += [u for u in undefined if u not in defined]
    return added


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
    parser.add_argument('--exe-uid3', default='0xE1A5C002')
    parser.add_argument('--capabilities', default='0x2000',
                        help='EXE capabilities; a DLL needs those of every process loading it')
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
            if absolute(t) not in archives:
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
    found = []
    for archive in archives:
        if not os.path.exists(archive):
            continue
        seen = {}
        for name, body, path in read_archive(archive):
            seen[name] = seen.get(name, 0) + 1
            size = sizes.get(f'{archive}({name})',
                             sizes.get(f'{archive}({os.path.basename(name)})'))
            if path is None:
                folder = os.path.join(extract, os.path.basename(archive))
                os.makedirs(folder, exist_ok=True)
                path = os.path.join(folder, f'{seen[name]}-{os.path.basename(name)}')
                with open(path, 'wb') as f:
                    f.write(body)
            found.append(dict(rank=rank(archive), order=len(found), path=path, size=size or 0,
                              archive=os.path.basename(archive),
                              name=os.path.basename(name), used=size is not None))
    added = close_members(found, objects)
    # (rank, order, path, size, archive name, member name)
    members = [(m['rank'], m['order'], m['path'], m['size'], m['archive'], m['name'])
               for m in found if m['used']]

    exe_objects = list(objects)
    per_image, shared_runtime, packable = [], [], []
    for m in members:
        if m[4].startswith('libsymbian_guest_runtime'):
            (per_image if PER_IMAGE.match(m[5]) else shared_runtime).append(m)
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
    unwind = [o for o in objects if UNWIND_OBJECTS.match(os.path.basename(o))]
    dll_script = os.path.join(os.path.dirname(script), 'browser_dll_image.ld')
    personalities = [t for t in command if t == '--undefined=symbian_native_leave_personalities']
    base = int(args.uid3_base, 16)
    modules = []
    for n, objs in enumerate(dlls):
        modules.append({'name': f'{args.name}{n}', 'uid3': hex(base + n),
                        'objects': [startup] + objs + unwind + per_image_paths,
                        'script': dll_script,
                        'convert_args': ['--capabilities', args.capabilities],
                        'link_flags': ['--icf=all', '--pic-veneer'] + personalities})
    exe_flags = ['--icf=all', '--pic-veneer']
    exe_flags += [t for t in command if t.startswith('--undefined=')]
    modules.append({'name': 'browser', 'kind': 'exe', 'uid3': args.exe_uid3,
                    'objects': exe_objects + per_image_paths, 'script': script,
                    'convert_args': ['--capabilities', args.capabilities],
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
    print(f'plan: {added} members added for references the EXE link dropped')


if __name__ == '__main__':
    main()
