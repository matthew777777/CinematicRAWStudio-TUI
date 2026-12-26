Ready-to-run CRAW TUI: browse `.craw` takes, develop them and export video or CinemaDNG from a terminal. Each package also has the decoder tools `craw_dec`, `craw2dng`, `craw_compact` and `craw_lite`.

## New in this version

- **RAW Lite takes:** `..._LITE.craw` files from RawLens (experimental: RAW compressed by the phone's video chip) are recognized. Press `u` on the take, or run `craw-tui convert -f take_LITE.craw`, to get a normal take beside the original. This needs FFmpeg.
- **`craw_lite`** does the same as a separate tool; `--codec 5` writes the smaller CRAW Dense.
- **Saved grades:** each take keeps its own grade in a small file beside it, and exports use it. Copy and paste grades between takes, or save them as presets.
- **Playback** at the take's frame rate, **scopes** (histogram and waveform) and a sharper preview.
- **Noise reduction** that uses the noise measured by the camera app.

## Downloads

| System | File |
|---|---|
| Windows 10/11, x64 | `craw-tui-@VERSION@-windows-x64.zip` |
| macOS 13.3+, Apple Silicon | `craw-tui-@VERSION@-macos-arm64.tar.gz` |
| macOS 13.3+, Intel | `craw-tui-@VERSION@-macos-x64.tar.gz` |
| Linux x64 (glibc 2.35+: Ubuntu 22.04, Debian 12, Fedora 36 or newer) | `craw-tui-@VERSION@-linux-x64.tar.gz` |

Unpack, then run `craw-tui` from a terminal in that folder (`craw-tui take.craw`, or `craw-tui -d FOLDER`). Video export needs [FFmpeg](https://ffmpeg.org/download.html) on your PATH. `SHA256SUMS.txt` lists the checksums.

## Opening on macOS

CRAW TUI is signed ad hoc but not yet notarized by Apple, so macOS may block it the first time. Use one of these:

- **Install from Terminal** (no warning at all; files fetched with `curl` are not quarantined). Apple Silicon shown; use `macos-x64` on Intel:
  ```
  curl -L https://github.com/matthew777777/CinematicRAWStudio-TUI/releases/download/@VERSION@/craw-tui-@VERSION@-macos-arm64.tar.gz | tar xz
  ./craw-tui-@VERSION@-macos-arm64/craw-tui
  ```
- **Downloaded in a browser:** run `craw-tui` once, then open System Settings → Privacy & Security, scroll down, click **Open Anyway** next to the craw-tui message, and run it again.
- **Or clear the quarantine flag** for the unpacked folder:
  ```
  xattr -dr com.apple.quarantine ~/Downloads/craw-tui-@VERSION@-macos-arm64
  ```

## Opening on Windows

The program is not code-signed yet. If SmartScreen shows "Windows protected your PC", click **More info** → **Run anyway**. No Visual C++ redistributable is needed.

## Not included

Mounting takes as a virtual CinemaDNG folder for DaVinci Resolve (`craw mount`), the `craw` launcher and phone pull need the full desktop install: see [Getting started](https://github.com/matthew777777/CinematicRAWStudio-Spec/blob/main/GETTING_STARTED.md).
