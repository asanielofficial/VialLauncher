# VialLauncher

Installs, updates and uninstalls VialSynth, VialFX and VialFX-Bundle from their latest GitHub releases.
Windows, macOS and Linux, with a Windows classic look on all three. Version 0.1 prototype.

## Build

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release

CMake downloads JUCE 7.0.12 (or pass `-DJUCE_DIR=<checkout>`). Linux needs the X11, FreeType, ALSA and
curl development packages (see `.github/workflows/build.yml`). The app is in `build/VialLauncher_artefacts/`.

## Where plugins go

Per-user folders, so no administrator rights are needed. "Change..." picks another folder (for the first
ticked format).

| | Default |
|---|---|
| Windows | `%LOCALAPPDATA%\Programs\Common\<VST3 or CLAP>` |
| macOS | `~/Library/Audio/Plug-Ins/<VST3, CLAP or Components>` |
| Linux | `~/.vst3`, `~/.clap`, `~/.lv2` |

## Behaviour

- Uses the plugin zips and tarball of each release, not the installers.
- Checks the download size, and the SHA-256 when GitHub supplies one.
- Uninstall removes only what the launcher recorded in `installed.json`. Presets and skins are not touched.
- A failed update keeps the previous version.

## Not done yet

- Detecting copies put in system folders by your installers (a DAW may then list a plugin twice).
- Writing to protected folders such as `C:\Program Files\Common Files` without running as administrator.
- Updating the launcher itself, release notes view, nightly channel, signing and packaging.

For offline testing, `VialLauncher --releases <folder>` reads `<repo>.json` files instead of GitHub.

## License

GPLv3, see `LICENSE`.
