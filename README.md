# giftool
Edit videos and GIFs locally: open a file, pick a tool, press Apply, then Save As. Requires CMake, Qt 6 and ffmpeg (in PATH).

## Install
- Ubuntu/Debian: `sudo apt install build-essential cmake qt6-base-dev ffmpeg gifsicle`
- macOS: `brew install cmake qt ffmpeg gifsicle`
- Windows: Qt 6 via the Qt installer, ffmpeg from ffmpeg.org with its `bin` folder in PATH

## Build
    cmake -B build
    cmake --build build --config Release

Linux: `./build/giftool`  
macOS: `./build/giftool.app/Contents/MacOS/giftool`  
Windows: `build\Release\giftool.exe` (run `windeployqt` on it first)

## License
GPL-3.0-or-later, see `LICENSE`.

## Install on Linux (menu entry and icon)
    cmake --install build --prefix ~/.local


External programs and their licenses: see `THIRD_PARTY.md`.
