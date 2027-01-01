# wkbrowser.exe

The user interface of BrowserNG, the browser of Symbian^3, on top of this engine. The sources are those of the Symbian Foundation's [web package](https://github.com/SymbianSource/oss.FCL.sf.mw.web/tree/50303e652d73bc9a7aa7031d35c50e9b285272aa/browserui/browser) under the [Eclipse Public License 1.0](LICENSE), as are the changes here.

| Directory | Contents |
| --- | --- |
| `BrowserApp*`, `Favourites*`, `Settings*` | The application, bookmarks and settings |
| `SrcData`, `loc` | Resources, and their texts in English and Chinese |
| `include` | Headers of the Symbian Foundation's packages that the SDK lacks. `Layouts.h`, `avkon.rsg`, `avkon.mbg` and `eikpriv.rsg` have only what the browser uses of AVKON's generated ones |
| `imports` | Ordinals of the phone's libraries that the SDK has no import library of |

`facade/` is linked into the program in place of `BrowserEngine.dll`. What BrowserNG had for WML, RSS feeds, search plug-ins, page miniatures, Flash and the browser's own history view is gone.

The program shares its bookmarks with the phone's browser, through the phone's favourites engine, and uses its download manager, the icons of its `browser.mif`, and the softkey icons of avkon, chosen by command because avkon finds them by the texts of its own language only. Settings are its own, in `C:\private\E1A5C002\settings.dat`.

BrowserNG's sources and the phone's headers name files in any case. `scripts/case-insensitive-includes.py` lets Clang find them on Linux.
