#!/usr/bin/env python3
"""Links one program as an EXE plus E32 DLLs that may import from each other.

The 808 loader refuses images with more than about 12 MB of code on E:, so the
browser's objects are partitioned into modules by a JSON spec. Each module is
linked against the other DLLs' import proxies; the export set of every DLL is
grown until no module imports a symbol its provider does not export.
"""

import argparse
import json
import os
import shutil
import struct
import subprocess
import sys

SHT_SYMTAB, SHT_DYNSYM = 2, 11
SHT_GNU_VERSYM, SHT_GNU_VERDEF, SHT_GNU_VERNEED = 0x6FFFFFFF, 0x6FFFFFFD, 0x6FFFFFFE
SHF_WRITE, SHF_ALLOC, SHF_GROUP = 1, 2, 0x200
STT_OBJECT, STT_FUNC = 1, 2
STB_GLOBAL, STB_WEAK = 1, 2
MAX_CODE = 12 * 1024 * 1024


class Elf:
    def __init__(self, path, writable=False):
        self.path = path
        with open(path, 'rb') as f:
            self.data = bytearray(f.read()) if writable else f.read()
        d = self.data
        if d[:4] != b'\x7fELF' or d[4] != 1 or d[5] != 1:
            raise SystemExit(f'{path}: not a 32-bit little-endian ELF')
        shoff, = struct.unpack_from('<I', d, 32)
        shentsize, shnum, shstrndx = struct.unpack_from('<HHH', d, 46)
        self.sections = []
        for i in range(shnum):
            name, typ, flags, addr, off, size, link, info, align, entsize = \
                struct.unpack_from('<10I', d, shoff + i * shentsize)
            self.sections.append(dict(name=name, type=typ, flags=flags, addr=addr, offset=off,
                                      size=size, link=link, info=info, entsize=entsize))
        strtab = self.sections[shstrndx]
        for s in self.sections:
            s['name'] = self.string(strtab, s['name'])

    def string(self, section, offset):
        start = section['offset'] + offset
        return bytes(self.data[start:self.data.index(0, start)]).decode()

    def symbols(self, kind):
        for index, s in enumerate(self.sections):
            if s['type'] != kind:
                continue
            names = self.sections[s['link']]
            for i in range(1, s['size'] // 16):
                p = s['offset'] + i * 16
                name, value, size, info, other, shndx = struct.unpack_from('<IIIBBH', self.data, p)
                yield dict(index=i, offset=p, name=self.string(names, name), value=value,
                           size=size, bind=info >> 4, type=info & 15, other=other, shndx=shndx)

    def section(self, kind):
        return next((s for s in self.sections if s['type'] == kind), None)

    def imports(self):
        """Returns {symbol: version name} for undefined dynamic symbols."""
        versym, verneed = self.section(SHT_GNU_VERSYM), self.section(SHT_GNU_VERNEED)
        versions = {}
        if verneed:
            names = self.sections[verneed['link']]
            p = verneed['offset']
            for _ in range(verneed['info']):
                _, cnt, _, aux, nxt = struct.unpack_from('<HHIII', self.data, p)
                q = p + aux
                for _ in range(cnt):
                    _, _, other, name, anext = struct.unpack_from('<IHHII', self.data, q)
                    versions[other] = self.string(names, name)
                    q += anext
                p += nxt
        result = {}
        for sym in self.symbols(SHT_DYNSYM):
            if not sym['name']:
                continue
            version = 0
            if versym:
                version, = struct.unpack_from('<H', self.data, versym['offset'] + sym['index'] * 2)
            if sym['shndx'] == 0 or version & 0x7FFF in versions:
                result[sym['name']] = versions.get(version & 0x7FFF, '')
        return result


def run(cmd, log):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    with open(log, 'a') as f:
        f.write(' '.join(cmd) + '\n' + r.stdout)
    if r.returncode:
        raise SystemExit(f'{os.path.basename(cmd[0])} failed ({r.returncode}), see {log}:\n'
                         + r.stdout[-6000:])


class Module:
    def __init__(self, spec, index, work):
        self.name = spec['name']
        self.kind = spec.get('kind', 'dll')
        self.uid3 = spec['uid3']
        self.index = index
        self.spec = spec
        self.dir = os.path.join(work, self.name)
        self.objects = []
        self.defined = {}   # symbol -> (type, size, comdat, writable)
        self.exports = set()

    @property
    def dll(self):
        return self.kind == 'dll'

    @property
    def target(self):
        return f'{self.name}.{"dll" if self.dll else "exe"}'


def prepare_objects(module, paths):
    """Copies objects with hidden globals made default, so DLLs can export and import them."""
    objdir = os.path.join(module.dir, 'obj')
    os.makedirs(objdir, exist_ok=True)
    for n, path in enumerate(paths):
        out = os.path.join(objdir, f'{n:05d}-{os.path.basename(path)}')
        elf = Elf(path, writable=True)
        for sym in elf.symbols(SHT_SYMTAB):
            if sym['bind'] not in (STB_GLOBAL, STB_WEAK):
                continue
            if sym['other'] & 3 in (1, 2):
                elf.data[sym['offset'] + 13] = sym['other'] & ~3
            if sym['shndx'] == 0 or sym['shndx'] >= 0xFF00 and sym['shndx'] != 0xFFF2:
                continue
            if sym['type'] not in (STT_OBJECT, STT_FUNC):
                continue
            section = elf.sections[sym['shndx']] if sym['shndx'] < len(elf.sections) else None
            comdat = bool(section and section['flags'] & SHF_GROUP)
            writable = bool(section and section['flags'] & SHF_WRITE) or sym['shndx'] == 0xFFF2
            entry = (sym['type'], sym['size'], comdat, writable, sym['bind'] == STB_WEAK)
            old = module.defined.get(sym['name'])
            if old is None or old[4] and not entry[4]:
                module.defined[sym['name']] = entry
        with open(out, 'wb') as f:
            f.write(elf.data)
        module.objects.append(out)


def localize_shared_data(modules, owner):
    """Makes non-owner modules import COMDAT data (inline/template statics).

    Every module would otherwise keep a private copy of the variable.
    """
    count = 0
    for m in modules:
        dup = {name for name, e in m.defined.items()
               if e[2] and e[3] and owner.get(name) not in (None, m)}
        if not dup:
            continue
        for path in m.objects:
            elf = Elf(path, writable=True)
            changed = False
            for sym in elf.symbols(SHT_SYMTAB):
                if sym['name'] in dup and sym['shndx'] not in (0,) and sym['bind'] in (STB_GLOBAL, STB_WEAK):
                    struct.pack_into('<IIBBH', elf.data, sym['offset'] + 4, 0, 0,
                                     (STB_GLOBAL << 4) | sym['type'], 0, 0)
                    changed = True
            if changed:
                with open(path, 'wb') as f:
                    f.write(elf.data)
        for name in dup:
            del m.defined[name]
        count += len(dup)
    return count


class Linker:
    def __init__(self, spec, args):
        self.sdk = spec['sdk']
        self.native = spec.get('native', os.path.join(self.sdk, 'bin', 'symbian-native'))
        self.work = os.path.abspath(args.work)
        self.log = os.path.join(self.work, 'split-link.log')
        self.system = [self.sdk_path(p) for p in spec.get('system_libraries', [])]
        self.modules = [Module(m, i, self.work) for i, m in enumerate(spec['modules'])]
        self.owner = {}

    def sdk_path(self, p):
        return p if os.path.isabs(p) else os.path.join(self.sdk, p)

    def tool(self, name):
        return os.path.join(self.sdk, 'bin', name)

    def write_definition(self, module, path, symbols):
        lines = ['EXPORTS']
        for ordinal, name in enumerate(sorted(symbols), 1):
            typ, size = module.defined[name][:2]
            line = f'{name} @ {ordinal} NONAME'
            if typ == STT_OBJECT:
                line += f' DATA {min(max(size, 1), 65535)}'
            lines.append(line)
        with open(path, 'w') as f:
            f.write('\n'.join(lines) + '\n')

    def write_proxy_sources(self, module, symbols, outdir):
        """Writes what proxy-sources would, for export sets beyond DEF limits."""
        asm = ['.syntax unified', '.arm', '.section ER_RO,"ax",%progbits', '.balign 4']
        for ordinal, name in enumerate(sorted(symbols), 1):
            kind = 'object' if module.defined[name][0] == STT_OBJECT else 'function'
            asm += [f'.global {name}', f'.type {name}, %{kind}', f'{name}:',
                    f'.word {ordinal}', f'.size {name}, 4']
        with open(os.path.join(outdir, 'exports.S'), 'w') as f:
            f.write('\n'.join(asm) + '\n')
        with open(os.path.join(outdir, 'exports.map'), 'w') as f:
            f.write(f'{module.target} {{ global:\n' +
                    ''.join(f'  {n};\n' for n in sorted(symbols)) + 'local: *; };\n')
        with open(os.path.join(outdir, 'proxy.ld'), 'w') as f:
            f.write('PHDRS { code PT_LOAD FLAGS(5); dynamic PT_DYNAMIC FLAGS(4); }\n'
                    'SECTIONS {\n . = SIZEOF_HEADERS;\n .text : { *(ER_RO) } :code\n'
                    + ''.join(f' {s} : {{ *({s}) }} :code\n' for s in
                              ('.dynsym', '.gnu.version', '.gnu.version_d', '.hash', '.dynstr'))
                    + ' .dynamic : { *(.dynamic) } :code :dynamic\n'
                    ' /DISCARD/ : { *(.comment) *(.ARM.attributes) }\n}\n')

    def build_proxy(self, module, definition, outdir, symbols=None):
        """Builds an import proxy from a DEF file, or directly from symbols."""
        os.makedirs(outdir, exist_ok=True)
        if symbols is None:
            run([self.native, 'proxy-sources', '--definition', definition,
                 '--target-dll', module.target, '--output', outdir], self.log)
        else:
            self.write_proxy_sources(module, symbols, outdir)
        obj = os.path.join(outdir, 'exports.o')
        run([self.tool('clang++'), '--target=armv5t-none-eabi', '-march=armv5t', '-c',
             os.path.join(outdir, 'exports.S'), '-o', obj], self.log)
        dso = os.path.join(outdir, f'{module.name}.dso')
        run([self.tool('ld.lld'), '-m', 'armelf', '-shared', '--hash-style=sysv',
             '--build-id=none', f'--soname={module.name}.dso',
             f'--version-script={os.path.join(outdir, "exports.map")}',
             '-T', os.path.join(outdir, 'proxy.ld'), obj, '-o', dso], self.log)
        return dso

    def link(self, module, proxies, output):
        script = self.sdk_path(module.spec.get('script', os.path.join(
            'cmake', 'dll_image.ld' if module.dll else 'exe_image.ld')))
        cmd = [self.tool('ld.lld'), '-m', 'armelf', '--target1-abs', '--no-undefined',
               '--emit-relocs', '--build-id=none', '-T', script, '--hash-style=sysv',
               '--no-dynamic-linker', '--as-needed', '--gc-sections',
               '-z', 'nocopyreloc', '-z', 'notext']
        if module.dll:
            exports = os.path.join(module.dir, 'exports.list')
            with open(exports, 'w') as f:
                f.write('{\n' + ''.join(f'  "{s}";\n' for s in sorted(module.exports)) + '};\n')
            cmd.append(f'--export-dynamic-symbol-list={exports}')
        cmd += module.spec.get('link_flags', [])
        cmd += module.objects
        cmd += [proxies[m.name] for m in self.modules if m is not module and m.name in proxies]
        cmd += self.system + ['-o', output]
        run(cmd, self.log)
        return Elf(output)

    def code_size(self, elf):
        return sum(s['size'] for s in elf.sections
                   if s['flags'] & SHF_ALLOC and not s['flags'] & SHF_WRITE and s['type'] != 8)

    def main(self):
        os.makedirs(self.work, exist_ok=True)
        open(self.log, 'w').close()
        for m in self.modules:
            os.makedirs(m.dir, exist_ok=True)
            prepare_objects(m, m.spec['objects'])
        # Lower modules own a symbol they share with higher ones.
        for m in self.modules:
            if m.dll:
                for name in m.defined:
                    self.owner.setdefault(name, m)
        moved = localize_shared_data(self.modules, self.owner)
        print(f'split-link: {moved} duplicate COMDAT data symbols now imported', flush=True)
        by_version = {m.target: m for m in self.modules if m.dll}

        # Provisional proxies export everything a DLL owns.
        proxies = {}
        for m in self.modules:
            if not m.dll:
                continue
            owned = [n for n, o in self.owner.items() if o is m]
            proxies[m.name] = self.build_proxy(m, None, os.path.join(m.dir, 'all-proxy'), owned)

        for round_ in range(1, 20):
            changed = False
            for m in self.modules:
                elf = self.link(m, proxies, os.path.join(m.dir, 'probe.elf'))
                for name, version in elf.imports().items():
                    provider = by_version.get(version)
                    if provider is None:
                        continue
                    if provider is m:
                        raise SystemExit(f'{m.name} imports its own {name}')
                    if name not in provider.exports:
                        provider.exports.add(name)
                        changed = True
            sizes = ', '.join(f'{m.name} {len(m.exports)}' for m in self.modules if m.dll)
            print(f'split-link: round {round_}: exports {sizes}', flush=True)
            if not changed:
                break
        else:
            raise SystemExit('export sets did not converge')

        final = {}
        for m in self.modules:
            if m.dll:
                m.definition = os.path.join(self.work, f'{m.name}.def')
                self.write_definition(m, m.definition, m.exports)
                final[m.name] = self.build_proxy(m, m.definition, os.path.join(m.dir, 'proxy'))
        failed = False
        for m in self.modules:
            elf_path = os.path.join(self.work, f'{m.name}.elf')
            elf = self.link(m, final, elf_path)
            size = self.code_size(elf)
            print(f'split-link: {m.target}: {size / 1048576:.2f} MiB code', flush=True)
            if size > MAX_CODE:
                print(f'split-link: {m.target} exceeds {MAX_CODE >> 20} MiB', file=sys.stderr)
                failed = True
            needed = {by_version[v] for v in elf.imports().values() if v in by_version}
            args = []
            for p in self.system:
                if p.endswith('.dso'):
                    args += ['--import-proxy', p]
            for d in sorted(needed, key=lambda x: x.index):
                args += ['--import-proxy', final[d.name]]
            out = os.path.join(self.work, m.target)
            extra = m.spec.get('convert_args', [])
            if m.dll:
                run([self.native, 'convert-dll', '--input', elf_path, '--definition',
                     m.definition, '--uid3', m.uid3] + args + extra + ['--output', out], self.log)
            else:
                run([self.native, 'convert-exe', '--input', elf_path, '--uid3', m.uid3,
                     '--kernel', 'eka2'] + args + extra + ['--output', out], self.log)
        if failed:
            raise SystemExit(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('spec')
    parser.add_argument('--work', required=True)
    args = parser.parse_args()
    with open(args.spec) as f:
        spec = json.load(f)
    Linker(spec, args).main()


if __name__ == '__main__':
    main()
