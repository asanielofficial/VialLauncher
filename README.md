# VialLauncher

Install and update [VialSynth](https://github.com/asanielofficial/vialsynth),
[VialFX](https://github.com/asanielofficial/vialfx) and
[VialFX-Bundle](https://github.com/asanielofficial/vialfx-bundle) from one window. For Windows, macOS and Linux.

![VialLauncher showing the VialFX-Bundle plugin list](docs/screenshot.png)

*Screenshot from the Linux build with sample version numbers.*

> **Status:** version 1.6. Built and unit-tested on Linux. Windows and macOS have had no hands-on testing yet.
> Please [report problems](https://github.com/asanielofficial/viallauncher/issues).

## Presets

The Presets tab adds presets, banks, zips, folders or links (drag and drop works too), and lets you search, move, rename,
delete, find duplicates, export a bank and back everything up. The Catalog tab installs curated packs. See
[docs/PRESETS.md](docs/PRESETS.md).

## Download

Get the file for your system from the [latest release](https://github.com/asanielofficial/VialLauncher/releases/latest).

| System | Installer | Portable |
|---|---|---|
| Windows | `VialLauncher-windows-setup.exe` | `VialLauncher-windows.zip` |
| macOS (Apple Silicon and Intel) | `VialLauncher-macos.pkg` | `VialLauncher-macos.zip` |
| Linux (x86_64) | `VialLauncher-linux-amd64.deb`, `VialLauncher-linux-x86_64.AppImage` | `VialLauncher-linux.tar.gz` |

- **Windows:** run the setup and choose whether to install for yourself or for all users (all users needs
  administrator rights).
- **macOS:** open the `.pkg`. It installs to Applications.
- **Debian, Ubuntu, Mint:** `sudo apt install ./VialLauncher-linux-amd64.deb`
- **AppImage:** `chmod +x VialLauncher-linux-x86_64.AppImage` and run it. It uses your system's libcurl and FreeType.

Removing VialLauncher does not remove the plugins it installed; use **Uninstall** inside it first if you want that.

The builds are not signed with a developer certificate. On Windows choose *More info > Run anyway*. On macOS
right-click the file and choose *Open*, or allow it in System Settings > Privacy & Security.

## Using it

1. Pick a product on the left, or **Ultracomb.** VialFX and VialSynth no longer contain Ultracomb; it is an effect pack. Installing either of them also installs the Ultracomb pack by default (switch it off in Preferences > General). Presets and projects made with the old built-in Ultracomb load into the pack.

**Everything** to work on all of them at once.
2. Tick the formats you want. Only VST3 is ticked to begin with. **Select all** ticks every format and plugin; **Select none** clears them.
3. For VialFX-Bundle, tick the plugins you want.
4. Choose a **Version** if you do not want the latest stable one (see below).
5. Press **Install**. The button reads **Update**, **Downgrade** or **Reinstall** when something ticked is already installed.
6. Rescan plugins in your DAW.

**Uninstall** removes the ticked items that VialLauncher installed. Presets and skins are kept.
**Refresh** asks GitHub for the latest versions again.

**Versions.** The Version drop-down lists the latest stable release, the nightly build (if the product has one) and every
older release, so you can go back to an older version: choosing one installs it over the current copy. For
**Everything** the choices are the latest stable release of each product, or the nightly build of each product that has one
(the others keep their latest stable release). Nightly builds are unsigned test builds made from the newest `main` commit; they
may be unstable, and VialLauncher says so before installing one. The installed version is shown next to each plugin
(a nightly shows as `nightly-` and its date).

## Effect packs

Extra effects for VialFX (and later VialSynth) are installed as **effect packs**: each one is a row in the list (Ultracomb is the first).
Tick **Effects**, choose **Shared** or **My folder**, and press **Install**. The packs come from the catalogue
[`packs.json`](https://github.com/asanielofficial/VialEffects) and are installed next to the plugins, in
`C:\Program Files\Common Files\Vial\Effects` / `%LOCALAPPDATA%\Vial\Effects` (Windows),
`/Library/Audio/Plug-Ins/Vial/Effects` / `~/Library/Audio/Plug-Ins/Vial/Effects` (macOS) or `/usr/lib/vial/effects` /
`~/.vial/effects` (Linux). A pack that needs a newer VialFX than the one VialLauncher installed is greyed out with the reason.
The host looks for packs when it starts, so restart your DAW (or use **Rescan effect packs** in the plugin for a library that
did not load). See [docs/EFFECT_PACKS.md](docs/EFFECT_PACKS.md).

## Themes and preferences

**Options > Theme** offers Bevel (Windows classic), Gel and Glass, and **Options > Dark Mode** switches
any of them to dark. **Options > Color** recolors a theme: Default (the theme's own colors), Teal, Green, Purple, Red,
Orange or Graphite. VialLauncher starts out green. The themes come from the `classic_look` module in
[classic-look](classic-look), shared with [Samplite Explorer](https://github.com/asanielofficial/Samplite-Explorer).

**Options > Preferences...** (Ctrl+, or Cmd+,) has:

- **General:** check for a new VialLauncher at startup, reopen the last selected product, ask before uninstalling.
- **Themes:** theme, color and light or dark mode, with a preview. **OK** or **Apply** puts it into effect.

![Preferences, Themes tab](docs/preferences.png)

## Formats

| Product | VST3 | CLAP | AU | LV2 | Standalone app |
|---|---|---|---|---|---|
| VialSynth | all | all | macOS | Linux | all |
| VialFX | all | all | macOS | all | |
| VialFX-Bundle | all | all | macOS | all | |

"all" means Windows, macOS and Linux. A format can be installed only if the product's latest release includes it.

## Where files go

Each format has its own folder list under the plugin list:

- **Shared** (the default): for all users.
- **My folder**: only for you, no administrator rights needed.
- **Browse...**: any other folder.

| | Shared (default) | My folder |
|---|---|---|
| Windows VST3, CLAP, LV2 | `C:\Program Files\Common Files\<format>` | `%LOCALAPPDATA%\Programs\Common\<format>` (LV2: `%APPDATA%\LV2`) |
| Windows standalone app | `C:\Program Files\VialSynth` | `%LOCALAPPDATA%\Programs\VialSynth` |
| macOS plugins | `/Library/Audio/Plug-Ins/<format>` | `~/Library/Audio/Plug-Ins/<format>` |
| macOS standalone app | `/Applications` | `~/Applications` |
| Linux plugins | `/usr/lib/<vst3, clap, lv2>` | `~/.vst3`, `~/.clap`, `~/.lv2` |
| Linux standalone app | `/usr/local/bin` | `~/.local/bin` |

AU plugins go in the `Components` folder. The standalone app gets no shortcut.

**Administrator rights.** Folders marked *(admin)* need them. When you install, update or uninstall there, your
system asks for permission: User Account Control on Windows, a password dialog on macOS, polkit (`pkexec`) on
Linux. VialLauncher itself keeps running without those rights; a short-lived copy of it makes the file changes.

**Changing folders.** If something is installed elsewhere, **Update** installs it in the selected folder and then
removes the old copy. VialLauncher warns you first, and also if another copy exists that it does not manage.

## Updating VialLauncher

At startup (unless turned off in Preferences) it compares its version with the latest release here. If there is a newer one, it offers to open the
download page. It does not replace itself: download the new file and swap it in.

## Safety and privacy

- It contacts GitHub only: to read the latest releases and to download the files you ask for.
- Downloads must come from the matching `asanielofficial` repository. Size is checked, and SHA-256 when GitHub supplies it.
- A failed update keeps the previous version.
- Uninstall deletes only what is recorded in `installed.json`, kept with the folder settings in
  `%APPDATA%\VialLauncher`, `~/Library/Application Support/VialLauncher` or `~/.config/VialLauncher`.

## Troubleshooting

| Message | What to do |
|---|---|
| *GitHub refused the request* | GitHub limits anonymous requests. Wait an hour and press **Refresh**. |
| *Administrator permission was not given* | Approve the prompt, or choose **My folder**. |
| *Cannot replace ... Close your DAW* | The plugin is in use. Close the DAW or app and try again. |
| *... is not in the download* | The latest release does not include that format. Untick it. |
| *installed.json is damaged* | Fix or delete the file. Deleting it makes VialLauncher forget what it installed. |

## Building

You need CMake 3.22 or newer and a C++17 compiler.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

CMake downloads JUCE 7.0.12, or pass `-DJUCE_DIR=<checkout>`. The app is built in `build/VialLauncher_artefacts/`.
Linux also needs the X11, FreeType, ALSA and curl development packages
(see [the workflow](.github/workflows/build.yml)).

For offline testing, `VialLauncher --releases <folder>` reads `<repo>.json` files instead of asking GitHub.

## Releasing

1. Set the version in `CMakeLists.txt`.
2. Write `.github/release-notes/<version>.md`.
3. Push the matching tag, for example `v1.1`. The workflow builds all three systems and publishes the release.

## License

GPLv3, see [LICENSE](LICENSE). Built with [JUCE](https://github.com/juce-framework/JUCE) 7.

## Release lists (`effects.json`)

A release may carry an asset named `effects.json` that lists the plugins it contains:
`{"effects":[{"name":"Vial Chorus"},{"name":"Vial Ultracomb"}]}`. VialLauncher reads it for the newest stable release and
the nightly build and greys out plugins that are not in the version you chose. Releases without it behave as before.
