# The browser

| Directory | Contents |
| --- | --- |
| `engine/` | `brwebkit.exe`, the process that runs WebKit, with its own HTTP and TLS |
| `client/` | What a browser needs to show pages of the engine process: the protocol, the window and its input |
| `browserng/` | `wkbrowser.exe`, the browser in the applications menu: [BrowserNG](browserng/README.md) |
| `shell/` | Its icon, and what replaces the engine of the phone's own browser |
| `facade/` | `BrowserEngine.dll`, which puts the engine into the phone's own browser |
| `setup/` | `brwebkitsetup.exe`, which copies that library to `C:\sys\bin` and removes it again |

A browser and the engine process talk through two message queues and a shared chunk. The engine draws into a window of its own above the browser's; it ends with the browser.

| | `wkbrowser.exe` | The phone's browser |
| --- | --- | --- |
| Log and `webkit.ini` | `C:\Data\WebKit` | `C:\Data\BrowserEngine` |
| Cookies and website storage | `C:\Data\WebKit` | `C:\private\E1A5C003` |
| Videos while they play | `E:\private\E1A5C003` | `E:\private\E1A5C003` |

`user-agent = ...` in `webkit.ini` replaces the User-Agent for every site, also the ones the engine picks for YouTube and Google. The browser reads the file when it starts.

Raise `KVersion` in `client/EngineProtocol.h` whenever the protocol changes: a browser starts only the engine of its own version.

## Disk use

| Data | Limit |
| --- | --- |
| HTTP cache | 32 MB or what the phone's browser asks for, and a quarter of the free space |
| IndexedDB | 16 MB a site, 48 MB in all, and 32 MB stay free |
| Local storage | 5 MB a site, 32 MB in all; the sites unused for longest go first |
| Videos | 64 MB stay free; on C: only where E: has no room |
