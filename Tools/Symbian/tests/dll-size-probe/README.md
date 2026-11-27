# DLL size probe

Answers whether a small executable can run WebKit from one large DLL on the
mass-memory drive. On the 808 the loader rejects executables with more than
about 12 MiB of code from E: (KErrNoMemory); this checks DLLs of the same and
larger sizes.

    SYMBIAN_SDK_PREFIX=... ./build.sh

`dllprobe.sis` installs everything on E:. Run `dllprobe` in fshell (no window,
it exits by itself) and read `C:\Data\dllprobe.txt`:

- `load dllprobe<N>.dll`: RLibrary::Load of a DLL with N MiB of code (4 and 12
  just under), the drive it came from and whether its first and last words
  read back right.
- `start dllshell<N>.exe`: a 100 KB executable that imports dllprobe<N>.dll
  statically, the way a launcher would import WebKit. `terminated 0` is a pass.

The padding is random two-bit bytes: EKA2L1's installer fails on files that
compress much more than that.
