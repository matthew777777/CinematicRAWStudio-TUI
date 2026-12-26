CRAW TUI @VERSION@

  craw-tui                 browse, develop and export .craw takes
  craw-tui take.craw       open a take
  craw-tui -d FOLDER       browse a folder of takes
  craw-tui info -f take.craw
  craw-tui export -f take.craw [-F codec] [-o OUTDIR]
  craw-tui profiles        list export codecs, gamuts and transfers

  craw-tui convert -f take_LITE.craw   RAW Lite to normal CRAW (needs FFmpeg)

  craw_dec, craw2dng, craw_compact, craw_lite: decoder command-line tools (run without
  arguments for usage).

Video export needs FFmpeg on your PATH: https://ffmpeg.org/download.html

macOS: this build is signed ad hoc, not notarized. If macOS blocks it, open
System Settings > Privacy & Security and click "Open Anyway", or run:
  xattr -dr com.apple.quarantine "<this folder>"
Downloading with curl avoids the warning entirely.

Windows: if SmartScreen warns, click "More info" > "Run anyway".

Source and licenses: https://github.com/matthew777777/CinematicRAWStudio-TUI
(see LICENSE, NOTICE and LICENSE-FTXUI.txt in this folder).
