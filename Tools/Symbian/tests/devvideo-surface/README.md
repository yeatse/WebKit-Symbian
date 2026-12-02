# DevVideo surface playback MVP

Plays H.264 elementary streams on the Nokia 808 through the hardware decoder
(`0x10204c21`) and the NGA hardware post-processor (`0x10273417`, else
`0x2003162a`), which displays each picture at its presentation time on a
graphics surface. The surface is the background of a full-screen window, the
way a video element would show under a transparent hole in the page. Pixels
never come back to the CPU.

The memory-output path of the same decoder drops every picture that needs
reordering (see `../devvideo-probe`). This path is how the system player
shows B-frame streams, so it is expected to handle them.

`CVideoSurfaceSink` (`VideoSurfaceSink.h`) is the part meant for a media
backend: it takes coded pictures in decoding order with their decoding and
presentation timestamps and owns the DevVideo pair, the clock and the
surface. `MMMFVideoSurfaceSupport` (`KUidMMFVideoSurfaceSupport`,
`0x1028340E`) is declared there; the SDK lacks it.

`main.cpp` plays each stream three times back to back (about 9 s) and logs to
`C:\Data\devvideosurface.txt`: initialization, surface events, decoded and
displayed picture counts against the clock every 500 ms, stream end, stalls
and fatal errors.

Build with `SYMBIAN_SDK_PREFIX=<sdk> ./build.sh`; it reuses the probe's
fixtures. In EKA2L1 the hardware devices do not initialize.
