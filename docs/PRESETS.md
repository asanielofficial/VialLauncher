# Presets and the preset catalog

## Where things go

Each pack is its own folder inside a plugin's data folder (`<data>/<Pack>/Presets`, `Wavetables`, `Samples`, `LFOs`,
`Skins`). The plugins already look there, so they need no changes. Warp shapes go to `<data>/User/Spectral Shapes/`.

| File | Goes to |
| --- | --- |
| `.vialfx` | VialFX |
| `.vialsynth`, `.vital` | VialSynth |
| wavetables, samples, LFOs, skins | the plugins ticked on the Presets tab (both by default) |

VialFX-Bundle keeps presets per effect in its own folders and is not managed here.

"Remove pack" deletes only the files the launcher installed and that have not been changed since.

## Catalog

The Catalog tab reads `presets.json` from the root of `asanielofficial/VialEffects` (empty until that file exists):

```json
{ "packs": [ {
  "id": "night-drive",
  "name": "Night Drive",
  "author": "Your name",
  "description": "Twelve basses and pads.",
  "version": "1.0",
  "url": "https://github.com/asanielofficial/VialEffects/releases/download/presets-night-drive/night-drive.zip",
  "sha256": "optional, of the file"
} ] }
```

`url` is an https link to a `.zip` or `.vitalbank`. Change `version` to offer an update. Only list content you made or
are allowed to redistribute. To try a catalog before publishing it: `VialLauncher --preset-catalog presets.json`.
