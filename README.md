# VialLauncher

Installs, updates and uninstalls VialSynth, VialFX and VialFX-Bundle from their latest GitHub releases.
Windows, macOS and Linux, with a Windows classic look on all three. Version 0.2 prototype.

At startup it checks this repository's latest release and offers to open the download page if it is newer.

**Releasing:** set the version in `CMakeLists.txt`, then push a matching tag (`v0.2.0`). The workflow builds all
three platforms and publishes the release.

**Formats:** VST3 and CLAP everywhere; AU on macOS; LV2 (VialSynth: Linux only); VialSynth standalone app.

## Build

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release

CMake downloads JUCE 7.0.12 (or pass `-DJUCE_DIR=<checkout>`). Linux needs the X11, FreeType, ALSA and
curl development packages (see `.github/workflows/build.yml`). The app is in `build/VialLauncher_artefacts/`.

## Where plugins go

Per-user folders, so no administrator rights are needed. "Change..." picks another folder (for the first
ticked format).

| Plugins | Default |
|---|---|
| Windows | `%LOCALAPPDATA%\Programs\Common\<VST3 or CLAP>` |
| macOS | `~/Library/Audio/Plug-Ins/<VST3, CLAP or Components>` |
| Linux | `~/.vst3`, `~/.clap`, `~/.lv2` |

On Windows, LV2 goes to `%APPDATA%\LV2`. The standalone app goes to `%LOCALAPPDATA%\Programs\VialSynth`,
`~/Applications` or `~/.local/bin`; no shortcut is created.

## Behaviour

- Installs from the zips and tarball of each release.
- Warns before installing if a system-wide copy exists, for example from an old installer.
- Checks the download size, and the SHA-256 when GitHub supplies one.
- Uninstall removes only what the launcher recorded in `installed.json`. Presets and skins are not touched.
- A failed update keeps the previous version.

## Not done yet

- Removing system-wide copies left by the old installers.
- Writing to protected folders such as `C:\Program Files\Common Files` without running as administrator.
- Replacing the launcher automatically (it only opens the download page), release notes view, nightly channel, signing and packaging.

For offline testing, `VialLauncher --releases <folder>` reads `<repo>.json` files (including `viallauncher.json`) instead of GitHub.

## License

GPLv3, see `LICENSE`.
