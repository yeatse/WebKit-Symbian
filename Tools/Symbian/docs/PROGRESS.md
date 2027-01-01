# Project progress

Checked items are implemented. Unchecked items are ordered by priority within each module.

## Build and distribution

- [x] ARMv6/VFPv2 cross-build with the Symbian SDK.
- [x] E32 image conversion and SIS packages; `jsc.exe` is distributed separately.
- [x] Automatic GitHub Actions builds, release tags and certificate signing.
- [x] Reproducible SDK interfaces, runtime libraries and build tools.
- [x] Three packages: the browser with the engine, the engine alone, and the library for the phone's own browser.
- [x] Byte-pair compressed programs with the ICU data in them; profile-guided build.
- [ ] Expand physical-device compatibility and performance coverage.

## JavaScript on ARM11

- [x] ARM LLInt, Baseline JIT and DFG with on-stack replacement.
- [x] Concurrent DFG compilation.
- [x] ARM RegExp JIT for Latin1 and UTF-16 subjects.
- [x] DFG integer remainder by constant powers of two.
- [x] Generic 32-bit DFG strict equality and inequality fast paths for values and branches.
- [x] Guarded VFPv2 `Math.trunc` paths in the native thunk and DFG.
- [x] ICU 70.1 and JavaScript internationalization.
- [x] Typed arrays, resizable buffers and garbage collection.
- [x] Dedicated Web Workers.
- [ ] Shared Workers.

## Rendering and graphics

- [x] HTML, CSS and Canvas 2D rendering with Skia CPU rasterization.
- [x] Ganesh GLES2 GPU rasterization for page tiles and Canvas 2D.
- [x] Shared BGRA textures, GPU Canvas copies and context resource lifetime management.
- [x] ARMv6 scalar raster pipeline with BGRA premultiplied surfaces.
- [x] System fonts, FreeType, HarfBuzz and WOFF2 web fonts.
- [x] Hardware composition through EGL and OpenGL ES 2.0.
- [x] Upstream Skia layer composition, image-set batching, masks, blend modes and filters.
- [x] Damage-aware composition with a persistent GPU frame.
- [x] One GL context for Skia and the compositor: tiles and frames drawn without waiting for the GPU, composed straight into the window.
- [x] WebGL 1 through ANGLE.
- [ ] Coordinated graphics and threaded tile painting.
- [ ] WebKit image atlases and tile DDL replay.
- [x] Page and scroll boxes of the main frame scrolled on the presentation thread, with fixed and sticky boxes, scroll snapping and nested scrolling.
- [x] Zooming with two fingers.
- [x] Element Fullscreen API, held sideways for wide videos.
- [ ] Scroll boxes in subframes on the presentation thread.

## Browser and input

- [x] Engine process of its own, shared by the browser and the phone's own browser.
- [x] Replacing the engine of the Nokia 808's own browser from the menu.
- [x] The Symbian Foundation's BrowserNG as the browser application, with the bookmarks and downloads of the phone.
- [x] Native form, selection, prompt and authentication dialogs.
- [x] Touch and pointer input, FEP text editing and plain-text system clipboard.
- [x] Text selection with a long press, handles and the phone's own command names.
- [x] The phone's menus for pressed links, images and text fields.
- [x] Privacy settings and downloads of the phone's own browser.
- [x] Settings in `webkit.ini`, including the User-Agent.
- [x] Scrolling and leaving a page whose scripts do not end.
- [x] Single-file uploads and downloads with save and cancel controls.
- [ ] Multiple-file uploads.
- [ ] Rich-text clipboard and Async Clipboard API.
- [ ] System sharing and notifications.

## Networking and security

- [x] HTTP, HTTPS, WebSocket and secure WebSocket.
- [x] Certificate chain, hostname and IP address verification.
- [x] IPv6 and HTTP/2.
- [x] HTTP disk cache with a size limit.
- [x] Waiting for the phone's connection, and starting it again after it closed.
- [x] HTTP Basic and Digest authentication.
- [x] Persistent cookies with SameSite support.
- [x] WebCrypto AES-CBC, AES-CTR, AES-GCM, AES-KW, HMAC, HKDF and PBKDF2.
- [x] WebCrypto RSA, ECDH, ECDSA and SHA algorithms.
- [ ] IAP proxy configuration, proxy authentication and DNS routing.
- [ ] System certificate store and client certificate selection.
- [ ] Ed25519 and X25519.
- [ ] Protected CryptoKey persistence and structured cloning.

## Storage and background work

- [x] localStorage and sessionStorage.
- [x] IndexedDB with persistent Blob storage and quota handling.
- [x] BroadcastChannel.
- [x] Limits for what sites keep on C:, a site and in all.
- [ ] Cookie Store API.
- [ ] Cache API and StorageManager.
- [ ] Service Workers.

## Media and audio

- [x] HTML audio and video playback through Symbian MMF, including URL sources.
- [x] Playback controls, volume and full screen.
- [x] Seeking within the downloaded part.
- [ ] Seeking beyond the downloaded part.
- [x] Web Audio with MMF PCM output and WAV decoding.
- [x] Core audio nodes, FFT processing and HRTF spatial audio.
- [ ] Video frames in Canvas 2D and WebGL textures.
- [ ] Media Session API.
- [ ] AudioWorklet and media-element PCM sources.
- [ ] Media Source Extensions and streaming-media integration.

## System integration

- [x] Chunk-backed heap growth and ARM runtime allocation support.
- [x] Native monotonic timing and connection and memory observers.
- [ ] Complete memory-pressure and online/offline lifecycle handling.
- [ ] Geolocation.
- [ ] Device orientation and motion sensors.
- [ ] Vibration API.

## Performance

- [x] Frame timing for rendering, uploads and image decoding.
- [x] Main-thread script, layout, paint and JIT compilation profiling.
- [x] Dirty-region tracking, incremental texture uploads and scrolling optimizations.
- [x] JIT compiler threads at UI priority, calmer tier-up and an integer remainder helper.
- [x] Timers held while a touch is handled.
- [x] JavaScriptCore and WTF built with `-O2`; compiler builtins enabled.
- [x] Main-thread thread-specific values without system calls.
- [x] Sampling profiler with symbolized system code.
- [x] Disk cache for the bytecode of scripts.
- [x] Graphics path switches in `webkit.ini`.
- [ ] Measure JIT compiler queue wait, compilation time and UI frame cost when tuning worker priority, pool size and inlining budgets.
- [ ] Measure Skia Canvas 2D and text rendering on Belle devices.
- [ ] Tune composited filter and mask surfaces.
- [ ] Add video frames as EGL textures.
- [ ] Add A3F DevSound output for Web Audio.

Set `frame-stats = on` in `C:\Data\WebKit\webkit.ini` to enable frame timing, open
`file:///C:/Data/WebKit/bench/index.html`, and summarize the browser log with
`tests/benchmarks/summarize-frame-stats.py`.

Three settings choose the graphics path, all on by default:

| Setting | On | Off |
| --- | --- | --- |
| `skia-compositor` | Layers composed on the GPU by Skia | Layers drawn by TextureMapper |
| `gpu-raster` | Page tiles painted on the GPU by Ganesh | Tiles painted on the CPU and uploaded |
| `shared-gl-context` | Skia and the compositor share one GL context and never wait for the GPU | Two contexts, synchronized with fences or `glFinish` |

## Application packaging

- [x] Install the browser and shared data on C:.
- [ ] Split large executable images into native DLLs.

See [Version comparison](VersionComparison.md) for the 2.52.6 and 2.54.2 adaptation differences.

See [ARM11 JavaScript performance](JavaScriptPerformance.md) for workloads and measured results.
