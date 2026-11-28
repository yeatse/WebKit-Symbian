# DLL limit probe

Finds the per-image limit of the 808 loader on E:. dll-size-probe showed that
an image with 12 MiB of code loads from E: and one with 16 MiB fails with
KErrNoMemory; this narrows the limit to 0.5 MiB and tells whether it counts
code alone or code and data together.

    SYMBIAN_SDK_PREFIX=... ./build.sh

The SDK's `symbian-native` needs patch 0012 for the relocation control.
`build.sh` prints the code, data and file size of every DLL. `dlllimit.sis`
installs everything on E:. Run `dlllimit` in fshell (no window, it exits by
itself) and read `C:\Data\dlllimit.txt`. Each DLL is loaded on its own, its
check is called and it is closed again:

- `dlllimcNNN.dll`: NNN/10 MiB of code, from 12.5 to 16 MiB.
- `dlllimcNNNd.dll`: the same code plus 0.75 MiB of data. If cNNN loads and
  the next step does not, `cNNNd` loading means that only code counts.
- `dlllimr120.dll`: 12 MiB of code with 192k code relocations, twice as many
  as the largest WebKit DLL.

`ok ... check 7` is a pass: the first and last words of the code, the
relocated pointers and the data read back right, after a word of every page
of the code was read. A `load` line with no result after it means the DLL
took the probe down.
