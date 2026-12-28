# The browser

| Directory | Contents |
| --- | --- |
| `engine/` | `brwebkit.exe`, the process that runs WebKit, with its own HTTP and TLS |
| `client/` | What a browser needs to show pages of the engine process: the protocol, the window and its input |
| `shell/` | `browser.exe`, the browser in the applications menu |
| `facade/` | `BrowserEngine.dll`, which puts the engine into the phone's own browser |
| `setup/` | `brwebkitsetup.exe`, which copies that library to `C:\sys\bin` and removes it again |

A browser and the engine process talk through two message queues and a shared chunk. The engine draws into a window of its own above the browser's; it ends with the browser.

| | `browser.exe` | The phone's browser |
| --- | --- | --- |
| Log and `webkit.ini` | `C:\Data\WebKit` | `C:\Data\BrowserEngine` |
| Cookies and website storage | `C:\Data\WebKit` | `C:\private\E1A5C003` |

Raise `KVersion` in `client/EngineProtocol.h` whenever the protocol changes: a browser starts only the engine of its own version.
