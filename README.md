# Cinematic RAW Studio — Terminal editor

`craw-tui` is a terminal application for browsing CRAW recordings, previewing a developed frame, making a basic grade and exporting video or CinemaDNG.

It is useful when you want to inspect or render a take without opening a full desktop editor. The program uses the shared [Decoder](https://github.com/matthew777777/CinematicRAWStudio-Decoder) for reading CRAW files. FFmpeg performs video encoding and must be available on your `PATH`.

## Install

For normal desktop use, install the complete toolset with the [shared installer](https://github.com/matthew777777/CinematicRAWStudio-Spec/blob/main/GETTING_STARTED.md). It builds this application together with the Encoder and Decoder.

## Build from source

Requirements:
- CMake 3.20 or newer.
- A C++20 compiler.
- Git and network access on the first build, because CMake downloads FTXUI 6.1.9.
- A sibling checkout of CinematicRAWStudio-Decoder.

Expected layout:

```
workspace/
  CinematicRAWStudio-Decoder/
  CinematicRAWStudio-TUI/
```

Build and test:

```sh
cmake -S CinematicRAWStudio-TUI -B build -G Ninja
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

If the Decoder checkout is elsewhere, pass `-DCRAW_DECODER_DIR=/path/to/CinematicRAWStudio-Decoder`.

## Open recordings

Start the browser:

```sh
craw-tui ~/Movies/CRAW
```

Or open one or more recordings directly:

```sh
craw-tui take.craw
craw-tui take-a.craw take-b.craw
```

The browser lets you move between folders and takes, mark clips, inspect metadata and preview the current look. The preview is a terminal approximation, not a substitute for judging colour on a calibrated display.

## Keyboard controls

| Key | Action |
|---|---|
| `Enter` | Open a folder or import a take. |
| `Tab` | Switch between browser and media pool. |
| `Space` | Mark or unmark a take. |
| `a` / `A` | Queue marked takes, or the current take; uppercase queues all takes. |
| `v` / `R` | Open or render the queue. |
| `x` | Cancel the active render. |
| `c`, `f`, `g`, `t` | Change codec, frame rate, gamut or transfer function. |
| `G` | Open grade controls. |
| `,` / `.` | Move preview by one frame. |
| `<` / `>` | Move preview by ten percent. |
| `e` / `E` | Decrease or increase exposure by one third of a stop. |
| `l` | Toggle lens-shading correction. |
| `y` | Toggle highlight clipping display. |
| `h` | Toggle half-resolution processing. |
| `b` | Toggle the browser. |
| `?` | Show help. |
| `q` | Quit. |

In grade mode, the available controls include exposure, temperature, tint, contrast, saturation, highlights, shadows and blacks. A value of zero resets the selected control.

## Export from the command line

Inspect a take and list available output profiles:

```sh
craw-tui info -f take.craw
craw-tui profiles
```

Render a take:

```sh
craw-tui export -f take.craw -F prores422hq -o exports/
```

The exact output profile and options depend on the FFmpeg build. Available formats may include ProRes, DNxHR, HEVC, H.264 and AV1. On Windows, hardware-encode profiles appear when FFmpeg provides the encoder and a one-frame test encode succeeds on the machine's GPU: AMD AMF (`av1_amf` needs an RDNA3-class part, e.g. Ryzen 7040/8040 APUs) and NVIDIA NVENC. macOS offers VideoToolbox profiles the same way. Demosaic and colour conversion stay on the CPU either way. CinemaDNG export is handled by the Decoder tools and does not require FFmpeg.

The renderer develops RAW frames using recorded black/white levels, recorded hot-pixel correction (`--no-hot-pixels` turns it off), optional lens-shading correction, demosaic, white balance and camera colour matrices before applying the selected output settings. Audio is read from the CRAW recording and muxed into the rendered output when supported by the selected container/codec.

For Resolve workflows that need original CinemaDNG frames rather than a rendered grade, use `craw2dng` or `craw mount` from the Decoder toolset.

## Codec compatibility

The codec ID is stored per frame, so a take can contain frames encoded with different codecs. Current readers support IDs 1–6. Codec 6 (CRAW Live VL) is lossy; the decoded values are the values retained by the recording, not the original sensor samples. Legacy IDs 1, 2 and 4 remain readable but are deprecated.

See the shared [codec registry and benchmark notes](https://github.com/matthew777777/CinematicRAWStudio-Spec/blob/main/BENCHMARKS.md). Codec-only benchmark results do not predict the speed of a complete render, which also includes RAW development, grading, FFmpeg encoding and storage.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The test targets cover RAW development, compaction compatibility, RAW14 handling and Live VL behaviour.

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
