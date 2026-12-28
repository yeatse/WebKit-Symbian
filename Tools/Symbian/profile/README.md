# Profile of the engine

`browser.profdata.xz` has the counters of the engine while it loaded and
scrolled pages, `browser.order.xz` the functions that ran, most used first.
`scripts/common.sh` builds with them unless `PROFILE` says otherwise: hot code
for speed, the rest for size, and the hot functions side by side in the image.

A profile fits the source it was taken from. Functions that changed since are
built without one, so take a new one after larger changes:

```sh
profile/build-runtime.sh /path/to/llvm-project/compiler-rt
export PROFILE=generate WEBCORE_BUILD=/path/to/a/new/directory BROWSER_BUILD=/path/to/another
scripts/build-webcore.sh && scripts/build-browser.sh
```

The compiler-rt has to be of the version of the SDK's compiler. The counters
are 23 MB of writable data, which the converter refuses: raise its limits in
`cpp/symbian/e32/e32.cc` (1 MiB of writable data, 256 MiB of ELF file) in a
build of its own and name that directory in `SYMBIAN_NATIVE_BUILD`.

Install the engine in the emulator and open pages in it. Creating
`C:\Data\brwebkit-profile.request` makes it write `C:\Data\brwebkit.profraw`.
Take one after a first visit, one after a second visit, which gets the
bytecode of scripts from the cache, and one after scrolling. Then:

```sh
profile/merge.py --profdata /path/to/llvm-profdata *.profraw
```

The profile names functions, and files without their directories.
