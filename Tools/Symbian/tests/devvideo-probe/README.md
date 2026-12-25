# DevVideo decoders

Answers what a MediaSource or WebCodecs backend could get from the phone's
video decoders through DevVideoPlay, below the MMF controllers that
`CVideoPlayerUtility2` uses: which decoders exist and which are accelerated,
what output they offer, whether decoded pictures can be read from memory, how
fast, and how many accelerated decoders run at once; and, for comparison, how
the MMF player utilities play the same kind of clips.

```sh
export SYMBIAN_SDK_PREFIX=/path/to/sdk
Tools/Symbian/tests/devvideo-probe/build.sh
```

The build needs host FFmpeg with libx264 for the test streams, which the SIS
installs to `C:\Data\devvideoprobe`. Install `devvideoprobe.sis` and run
`devvideoprobe all` in fshell for every test below, or `devvideoprobe` for
the decoder list, the `r0` streams and the player tests without the
contention runs. The DevVideo part shows no window and stops starting
decodes after five minutes; the player part then plays full screen for one
to three minutes more. Each decode or playback runs in a thread of its own
and stops after 20 s, or
once the decoder has neither taken input nor returned a picture for 3 s; a
thread still blocked in a DevVideo call after 30 s is killed and reported as
`stuck in <step>`. The results are in
`C:\Data\devvideoprobe.txt`:

- every decoder with its identifier, manufacturer, accelerated and direct
  display flags, maximum picture size, bitrate and rates, formats, and coding
  standard information (where profile and level limits may show), then every
  post-processor with its formats and operations;
- for each stream (H.264 baseline 320x180, main 640x360, high 1280x720 and
  1920x1080, the main and high ones both with two B-frames and as `ipp`
  without B-frames, plus main 640x360 with one B-frame (`b1`) and with two
  B-frames that are never references (`flat`), and the three B-frame streams
  with `max_num_reorder_frames` set to 0 in their SPS (`r0`, written by
  `rewrite-reorder.py`), whose pictures a decoder honouring it returns in
  decoding order; MPEG-4 Visual 640x360, H.263 352x288; 3 s each, access
  unit delimiters in the H.264 streams, whose decoding and presentation
  timestamps come from `<stream>.ts`) and each decoder that claims its format:
  the output formats offered, the buffer options, and a decode into the first
  YUV or RGB memory format, one coded picture per input buffer, as fast as
  the decoder takes them: the pictures returned, when the last one came and
  the rate up to it, the first picture's format, size and mean luma, the
  first 24 output timestamps, and the DevVideo picture counters;
  streams larger than a decoder's maximum picture size are skipped;
  accelerated decoders also decode each `ipp` stream into planar YUV 4:2:0
  (`-420p`), and the main 640x360 B-frame stream once per change that might
  get it past the first B-frames: asking for pictures every 20 ms as well
  (`-poll`), room for 16 pictures after the decoder (`-postbuffer`), input as
  arbitrary stream sections (`-arbitrary`) or as not in decoding order
  (`-notinorder`), synchronized decoding against a clock started with the
  decode (`-clock`), at least 16 input buffers (`-inputs16`), and the
  combination `-poll+postbuffer+clock+inputs16`; the rate leaves out
  writing the saved picture;
- 1 to 4 accelerated H.264 decoders decoding the first second of the
  640x360 `ipp` stream together, until one fails;
- the MP4 muxes of the main 640x360, high 1280x720 and 1920x1080 B-frame
  streams played full screen by `CVideoPlayerUtility` with a window, and the
  last two by `CVideoPlayerUtility2` with a display window: open and prepare
  times, the clip's format, size, rate and duration, when play completes and
  with which error, the position every 250 ms, a screen copy at 1.5 s, and
  the MMF events; then the 720p clip in each utility paused at 1 s for five
  `GetFrameL(EColor16M)` frames, with their latency, before playing on;
- the 1080p clip playing in `CVideoPlayerUtility2` while the first
  accelerated H.264 decoder decodes the 640x360 `ipp` stream from 1.5 s
  later, and the decoder first with `CVideoPlayerUtility` playing the 720p
  clip from 0.5 s later, to show whether the player and DevVideo share the
  hardware.

The middle picture of each decode is written to
`C:\Data\devvideoprobe\out\<decoder>-<stream>-<width>x<height>.yuv` (or
`.rgb`). The first `GetFrameL` frame and the screen copy of each playback
are written next to them as `<player>-<clip>-frame-…` and `-screen-…`, as
24-bit BGR. View them with:

```sh
ffplay -f rawvideo -pixel_format yuv420p -video_size 640x360 file.yuv
ffplay -f rawvideo -pixel_format bgr24 -video_size 640x360 file.bgr
```

A decoder that offers only surface buffers (`surface buffer` in the format
list, no memory format) is reported as `no memory output format`; that output
needs the surface custom interface, which this probe does not exercise.

In EKA2L1 the Broadcom decoders fail `Initialize` with -5 because the
hardware driver is not emulated; the software decoders decode. The players
there are EKA2L1's own: they play and report positions but return no
`GetFrameL` frames.
