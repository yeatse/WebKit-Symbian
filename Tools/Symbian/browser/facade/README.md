# The engine in the phone's own browser

The phone's `browserng.exe` keeps its windows, bookmarks, settings and downloads. The library behind it, `BrowserEngine.dll`, is replaced by a small one with the same exports that shows the pages of `brwebkit.exe`.

This works on phones whose `BrowserEngine.dll` has the 86 exports of the Nokia 808's. **Replace system browser** in the menu of `wkbrowser.exe` compares the exports of the phone's library first. By hand, extract `BrowserEngine.zip` to `C:\`, install `symbian-webkit-engine.sis` and restart the phone. Remove `C:\sys\bin\BrowserEngine.dll` and restart to get the ROM's engine back; an empty file `C:\Data\BrowserEngine\stock-engine` does the same without removing it.

**Settings > Privacy** works on the engine's data: cookies can be refused, and **Clear privacy data** clears its cache, cookies and history, and with **All** also local storage and databases. The engine saves no form data or passwords, and asks for no permission to store data, so **Form data saving** and the lists of allowed sites have no effect.

## Building

The library needs headers and import libraries of Nokia's Symbian Belle SDK, so `prebuilt/BrowserEngine.dll` is committed. After a change in `client/` or `facade/`:

1. Raise `VERSION` in `facade.mmp`; `wkbrowser.exe` offers the update by it.
2. Build with `sbs -b bld.inf -c armv5_urel_gcce4_4_1`.
3. Run `prebuilt/update.py BrowserEngine.dll` with the result.

`package-sis.sh` fails while the library is older than its sources.

`generate-exports.py` writes `ForwardedExports.inc`, the exports passed on to the ROM's library, and `browserengine.def`.
