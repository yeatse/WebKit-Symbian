# WebKit for Symbian

A native web browser for Nokia Symbian^3, Anna and Belle phones, including the N8, E7, C7, X7 and 808 PureView. This branch brings WebKit 2.54.2 to their ARM11 processors.

## Features

- Modern HTML, CSS and JavaScript, with ARM11 just-in-time compilation.
- Touch controls, the phone's keyboard and input methods, copy and paste, and file uploads and downloads.
- Accelerated graphics, WebGL 1, audio and video playback, and Web Audio.
- Can replace the engine of the phone's own browser.
- HTTPS, bookmarks, browsing history and persistent website storage.
- Multilingual text and web fonts.

## Download

- **Tagged builds:** choose a version from [Releases](https://github.com/yeatse/WebKit-Symbian/releases).
- **Latest build:** sign in to GitHub, open the latest successful [Symbian build for this branch](https://github.com/yeatse/WebKit-Symbian/actions/workflows/symbian.yml?query=branch%3A2.54.2-symbian), and download an artifact.

| Package | Contents |
| --- | --- |
| `symbian-webkit.sis` | Everything: a browser of its own in the applications menu, which can also replace the engine of the phone's browser |
| `symbian-webkit-engine.sis` | The engine alone, for use with `BrowserEngine.zip` |
| `BrowserEngine.zip` | `sys\bin\BrowserEngine.dll`, which makes the phone's own browser use the engine |

Most people need only the first. Install it and launch WebKit from the applications menu. To use the engine in the phone's own browser too, choose **Options > Replace system browser** and restart the phone; the same menu restores the original. This is offered on phones whose browser has the same interface as the Nokia 808's.

To do it by hand, install `symbian-webkit-engine.sis` instead, extract `BrowserEngine.zip` to `C:\` and restart the phone. Install one of the two SIS packages, not both.

The packages use system capabilities, so the phone must accept unsigned packages with all capabilities (a patched installation server).

[Development](Tools/Symbian/docs/Development.md) · [Project progress](Tools/Symbian/docs/PROGRESS.md) · [Testing](Tools/Symbian/docs/TESTING.md)
