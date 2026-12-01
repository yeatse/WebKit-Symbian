# DevVideo decoders

Answers what a MediaSource or WebCodecs backend could get from the phone's
video decoders through DevVideoPlay, below the MMF controllers that
`CVideoPlayerUtility2` uses: which decoders exist and which are accelerated,
what output they offer, whether decoded pictures can be read from memory, how
fast, and how many accelerated decoders run at once.

```sh
export SYMBIAN_SDK_PREFIX=/path/to/sdk
Tools/Symbian/tests/devvideo-probe/build.sh
```

The build needs host FFmpeg with libx264 for the test streams, which the SIS
installs to `C:\Data\devvideoprobe`. Install `devvideoprobe.sis` and run
`devvideoprobe` in fshell. It shows no window and exits within about four
minutes. Each decode runs in a thread of its own and stops after 20 s, or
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
  B-frames that are never references (`flat`); MPEG-4 Visual 640x360, H.263 352x288; 3 s each, access
  unit delimiters in the H.264 streams, whose decoding and presentation
  timestamps come from `<stream>.ts`) and each decoder that claims its format:
  the output formats offered, the buffer options, and a decode into the first
  YUV or RGB memory format, one coded picture per input buffer, as fast as
  the decoder takes them: the pictures returned, when the last one came and
  the rate up to it, the first picture's format, size and mean luma, the
  first output timestamps, and the DevVideo picture counters;
  streams larger than a decoder's maximum picture size are skipped;
  accelerated decoders also decode each `ipp` stream into planar YUV 4:2:0
  (`-420p`), and the main 640x360 B-frame stream three more times: asking
  for pictures every 20 ms as well (`-poll`), with room for 16 pictures
  after the decoder (`-postbuffer`), and as arbitrary stream sections
  (`-arbitrary`); the rate leaves out writing the saved picture;
- 1 to 4 accelerated H.264 decoders decoding the first second of the
  640x360 `ipp` stream together, until one fails.

The middle picture of each decode is written to
`C:\Data\devvideoprobe\out\<decoder>-<stream>-<width>x<height>.yuv` (or
`.rgb`). For planar YUV 4:2:0 view it with:

```sh
ffplay -f rawvideo -pixel_format yuv420p -video_size 640x360 file.yuv
```

A decoder that offers only surface buffers (`surface buffer` in the format
list, no memory format) is reported as `no memory output format`; that output
needs the surface custom interface, which this probe does not exercise.

In EKA2L1 the Broadcom decoders fail `Initialize` with -5 because the
hardware driver is not emulated; the software decoders decode.
