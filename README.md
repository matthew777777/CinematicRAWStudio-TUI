# Cinematic RAW Studio — Terminal editor

**RAW video, developed in your terminal.**

`craw-tui` is a fast, keyboard-driven editor for CRAW recordings. Browse your takes, preview a properly developed frame, dial in a grade and export video or CinemaDNG without leaving the shell or launching a heavyweight desktop editor. It works great over SSH, on a render box, or anywhere you just want answers fast.

- **See the real picture.** Frames are developed from the RAW sensor data using the shared [Decoder](https://github.com/matthew777777/CinematicRAWStudio-Decoder).
- **Grade and go.** Make a basic grade, then render video through FFmpeg (needs to be on your `PATH`) or hand off CinemaDNG to a full editor.
- **Download and run.** Ready-made builds for Windows, macOS and Linux include the companion `craw_dec`, `craw2dng`, `craw_compact` and `craw_lite` tools.

## Install

Ready-made downloads for Windows, macOS (Apple silicon and Intel) and Linux are on the [Releases](https://github.com/matthew777777/CinematicRAWStudio-TUI/releases) page; each package also contains `craw_dec`, `craw2dng`, `craw_compact` and `craw_lite`. On macOS the programs are signed ad hoc, not notarized: the first time, open them with right-click > Open, or run `xattr -dr com.apple.quarantine` on the unpacked folder.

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

### RAW Lite takes

RAW Lite takes (`..._LITE.craw`, an experimental RawLens format) are RAW compressed by the phone's video chip. They need converting to a normal take once: press `u` on the take, or run

```sh
craw-tui convert -f take_LITE.craw
```

This needs FFmpeg on your `PATH`. The new take is written beside the original and is several times larger, so keep the small original for your archive.

### Preview quality

Terminals that can show pictures get a real image instead of coloured half-blocks. The kind is detected from the terminal:

| Terminal | Preview |
|---|---|
| Kitty, Ghostty | Kitty graphics |
| iTerm2, WezTerm | iTerm2 inline images |
| Windows Terminal, foot, mlterm, contour | Sixel |
| Apple Terminal, tmux, screen, others | half-blocks |

Choose one yourself with `craw-tui --graphics kitty|iterm|sixel|blocks` or the `CRAW_TUI_GRAPHICS` environment variable, for example when a terminal inside tmux passes images through.

### Grades and presets

Each take keeps its own grade. It is saved beside the take as `take.craw.grade.json` whenever it changes, and the media pool marks graded takes with ◆. If the take's folder is read-only, the grade is saved in the config folder instead (`~/.config/craw-tui`, or `%APPDATA%\craw-tui` on Windows; `CRAW_TUI_CONFIG` overrides it). Setting a grade back to neutral removes the file. `craw-tui export` uses the saved grade too, unless you pass `--no-grade`.

Presets are named grades saved in the config folder's `presets` folder. They can be applied to any take.

### Playback, scopes and noise reduction

`p` plays the take at its own frame rate and skips frames that arrive late. The frame line shows the rate actually reached. `s` shows an RGB histogram or a luma waveform in place of the Clip panel, with the share of clipped and crushed pixels.

Noise reduction (`n`, or *Denoise* in grade mode) uses the noise model the camera recorded in the take (SPEC 2.1), so it smooths flat areas in proportion to their real noise and leaves edges alone. Takes without a noise model are left unchanged.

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
| `C` / `P` | Copy the grade; paste it onto the marked takes, or the current take. |
| `S` / `L` | Save the grade as a preset; apply a preset. |
| `p` | Play or pause. |
| `s` | Cycle the scopes: histogram, waveform, off. |
| `,` / `.` | Move preview by one frame. |
| `<` / `>` | Move preview by ten percent. Click the bar under the preview to seek. |
| `e` / `E` | Decrease or increase exposure by one third of a stop. |
| `n` | Cycle noise reduction: off, 0.5, 1, 1.5. |
| `l` | Toggle lens-shading correction. |
| `y` | Toggle highlight clipping display. |
| `h` | Toggle half-resolution processing. |
| `b` | Toggle the browser. |
| `?` | Show help. |
| `q` | Quit. |

In grade mode, the available controls include exposure, temperature, tint, contrast, saturation, highlights, shadows, blacks and denoise. A value of zero resets the selected control.

The render queue shows the time left for the active render. If FFmpeg is missing, the status line says how to install it on your system.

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

The take's saved grade is applied first. `-e EV` then adds to its exposure, `--denoise S` (0 to 2) replaces its noise reduction, and `--no-grade` ignores the saved grade. `craw-tui --help` lists every option and `craw-tui --version` prints the version.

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

The test targets cover RAW development, compaction compatibility, RAW14 handling, Live VL behaviour, the terminal image encoders and detection, saved grades and presets, noise reduction and the scopes. GitHub Actions runs them on Windows, macOS and Linux for every push.

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
