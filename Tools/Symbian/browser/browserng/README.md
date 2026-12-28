# The engine in the Nokia 808's own browser

The ROM's `browserng.exe` keeps its windows, bookmarks, settings and downloads. The library behind it, `BrowserEngine.dll`, is replaced by a small one that runs WebKit in a process of its own.

- `facade/`: the replacement of `BrowserEngine.dll`, with the ROM's exports. Built with Nokia's Belle SDK.
- `engine/`: the engine process, built by `ENGINE=1 scripts/build-browser.sh`.
- `EngineProtocol.h`, `EngineChannel.*`: what the two say to each other.
- `standalone/`: a copy of the browser as a program of its own.

`scripts/package-browserng.sh` makes two packages, which can be installed side by side. Both contain their own TLS and HTTP and need no `ssl.dll`.

| | Integrated | Standalone |
| --- | --- | --- |
| Files | `brwebkit.sis` and `browserengine.zip`, extracted to `C:\` | `wkbrowser.sis` |
| Phone's browser | uses this engine | unchanged |
| Links from other programs | open in this engine | open in the phone's browser |
| Bookmarks | the phone's browser's | shared with it |
| Settings, cookies, history | the phone's browser's | its own |
| Logs and `webkit.ini` | `C:\Data\BrowserEngine` | `C:\Data\WebKitBrowser` |

Both need a phone that accepts unsigned system capabilities. An empty file `stock-engine` in the log directory brings back the ROM's engine.

The standalone package contains software from the phone. `standalone/make-shell.py` makes it from the user's own ROM (`ROM_DRIVE`); do not publish the result.
