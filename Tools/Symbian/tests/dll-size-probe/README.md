# DLL size probe

Checks how WebKit can be installed on the mass-memory drive. On the 808 the
loader rejects any image, EXE or DLL, with more than about 12 MiB of code from
E: (KErrNoMemory); a launcher with one large WebKit DLL failed the same way at
16 MiB. This checks whether several images under the limit load together.

    SYMBIAN_SDK_PREFIX=... ./build.sh

`dllprobe.sis` installs everything on E:. Run `dllprobe` in fshell (no window,
it exits by itself) and read `C:\Data\dllprobe.txt`:

- `load dllpart<N>.dll`: dllpart0 to dllpart6 have 12 MiB less 64 KiB of code
  each and each imports the one before, as WebCore imports JavaScriptCore.
  They stay loaded together, 84 MiB in all. `N+1 of N+1 parts right` means
  every part reached through the chain read back its first and last word.
- `start dllshell.exe`: a small executable that imports dllpart6, and through
  it all seven, statically. `terminated 0` is a pass.

The padding is random two-bit bytes: EKA2L1's installer fails on files that
compress much more than that.
