# Effect packs: draft specification

Status: **format 1 is implemented** in VialFX (loader, `docs/EFFECT_PACKS_HOST.md` there) and in VialLauncher 1.6 (install, uninstall, host
version check). VialSynth has no loader yet. Packs and the shared effect source live in `asanielofficial/VialEffects`.

## 1. Goal

Let a user install extra effects with VialLauncher and have both **VialSynth** and **VialFX** offer them, without
rebuilding either plugin. One pack is installed once, into one shared folder, and either host loads it.

Today every effect is compiled in (`third_party/vial-effects/effects/<id>/`, fixed slots such as Ultracomb = 16, 17 types
in all). Compiled-in effects stay as they are. Packs add effects beyond them.

## 2. Pack layout

A pack is a folder, shipped as a zip, named `<id>-<version>-<os>.zip`:

```
<id>/
  effect.json            description and parameters (section 3)
  <id>.<ext>             native library: .dll (Windows), .dylib (macOS), .so (Linux)
  skin/ (optional)       images for a custom panel
  LICENSE
```

One zip per OS and CPU (`windows-x64`, `macos-universal`, `linux-x64`). Packs have no installer and no scripts: installing
is copying the folder, uninstalling is deleting it.

## 3. `effect.json`

Reuses the existing `vial-effects` fields so Ultracomb can be the pilot. New or changed fields are marked (new).

| Field | Meaning |
|---|---|
| `id` | Lowercase letters, digits, `_`. Unique. Also the folder name. |
| `name`, `title`, `description` | Display texts. |
| `version` (new) | Pack version, `major.minor.patch`. |
| `format` (new) | Pack format version, `1`. A host refuses a higher number than it knows. |
| `hosts` (new) | `{"vialsynth": "1.4", "vialfx": "1.7"}`: the first version of each host that can load it. A host that is absent cannot load the pack. |
| `library` (new) | Library file name per platform, e.g. `{"windows":"ultracomb.dll"}`. |
| `params` | Same as today: `id`, `min`, `max`, `default`, `scale`, `units`, `display`, `strings`, `display_multiply`, `post_offset`. |
| `module`, `section`, `sources`, `requires`, `slot` | Build-time only; **not used** by packs (a pack has no fixed slot, see 5). |

Parameter ids never change within a major version of a pack: saved presets refer to them.

## 4. Native interface (`vial_effect.h`, C ABI)

A pack exports one function, `const VialEffectApi* vial_effect_entry (uint32_t hostApiVersion)`. The returned table, all
plain C so any compiler can build packs:

- `create (sampleRate, maxBlock, channels) -> instance`, `destroy`, `reset`
- `setParam (instance, index, value)` (called from the audio thread, must not allocate)
- `process (instance, float** in, float** out, int frames)`, in place allowed
- `latencySamples (instance)`, `tailSamples (instance)`
- `saveState` / `loadState` (opaque bytes, optional)

No exceptions or C++ types cross the boundary, and the library may not call back into the host except through a table the
host passes to `create` (logging only, in format 1).

## 5. Host behaviour (VialSynth and VialFX)

1. **Folder.** Scan the shared effects folder at start-up and on a "Rescan effects" command (section 6). Skip anything that fails
   to load, with a visible message in the host. A broken pack never stops the plugin from loading.
2. **Slots.** Pack effects occupy **dynamic slots**, listed after the built-in ones. Built-in slots are unchanged.
3. **Presets.** A preset refers to a pack effect by `id` and parameter ids, never by slot number. If the pack is missing, the preset
   still loads and that effect is bypassed with a "missing: <name>" note.
4. **Modulation.** The modulation matrix addresses `<id>.<param id>` for pack effects.
5. **UI.** A panel generated from `params` (knobs, switches from `strings`). A custom panel is a later, separate extension.
6. **Threads and safety.** Libraries are loaded on a worker thread, never the audio thread. A pack is not sandboxed: it is native
   code. Hosts show a one-time notice the first time an unknown pack is loaded.
7. **Host version check.** Load only if `hosts[<this host>]` is present and not newer than the running host.

## 6. Where packs live (shared)

| OS | Shared (admin) | User |
|---|---|---|
| Windows | `C:\Program Files\Common Files\Vial\Effects` | `%LOCALAPPDATA%\Vial\Effects` |
| macOS | `/Library/Audio/Plug-Ins/Vial/Effects` | `~/Library/Audio/Plug-Ins/Vial/Effects` |
| Linux | `/usr/lib/vial/effects` | `~/.vial/effects` |

Both hosts scan both locations. A custom folder may be set in either host's settings; VialLauncher can install there too (as it
already offers for plugin formats).

## 7. Releases and discovery

- Each pack is released from its own GitHub repository with a stable tag and an optional `nightly` pre-release, like the plugins.
- A **catalog**, `packs.json`, in `asanielofficial/VialEffects` (one file, edited by pull request; extra catalogs are allowed, see section 9), lists the packs:
  `{"packs":[{"id":"ultracomb","name":"Ultracomb","repo":"VialEffects","tag_prefix":"ultracomb-","description":"...","hosts":["vialsynth","vialfx"]}]}`.
  A pack released from a shared repository (VialEffects) sets `tag_prefix`: its stable tags are `<prefix>v<version>` (`ultracomb-v1.0.0`)
  and its nightly is `<prefix>nightly`. Without `tag_prefix` every release of `repo` belongs to the pack.
  VialLauncher reads this one file, so a new pack appears without a launcher update. Each pack release carries the zips per OS and
  a `pack.json` copy of its `effect.json` summary for the launcher's version and host checks.
- Built-in effects keep being listed in each plugin release's `effects.json` (already implemented in VialLauncher 1.5).

## 8. VialLauncher behaviour

- A new **Effects** entry under Everything, and per host: tick packs, choose a version (latest, older, nightly), Install, Update,
  Downgrade, Uninstall, as for plugins.
- A **Folder** dropdown for Effects: Shared, User or Custom, with the admin prompt for shared locations.
- Greyed out with a reason: "needs VialFX 1.7 or newer" (compares with the installed host from the install record), "no build for
  this system".
- Installed packs are recorded in `installed.json` like plugins (id, version, path). Update moves nothing unless the folder changed.
- After installing, the status line says to use "Rescan effects" in the host (or restart the DAW).

## 9. Decisions (2026-12-18)

1. **Catalog:** one `packs.json` in a new repository (`asanielofficial/VialEffects`).
2. **Pilot:** Ultracomb, so the loader must handle its `freq_shifter` dependency and its parameter set.
3. **Host order:** VialFX gets the loader first; VialSynth follows (porting the `vial-effects` framework there first).
4. **Third-party catalogs:** allowed. The launcher has an Effects setting "Catalogs" (a list of URLs, the default catalog first).
   Packs from any other catalog are marked **unverified** and need an extra confirmation before install, because a pack is native
   code that runs inside the DAW. The launcher never hides which catalog a pack came from.
5. **UI:** generated panel from `params` only in format 1.

Still open:

- **Signing:** macOS needs packs signed (or ad-hoc signed and quarantine-cleared by the launcher); Windows may warn on unsigned DLLs.
  Proposal: ad-hoc sign on macOS in the pack's CI; document the Windows warning.
- **Third-party packs and `hosts`:** a third-party pack may target a host version that does not exist yet; the launcher treats an unknown
  version as "not compatible" and greys it out.

## 10. Work breakdown

1. Agree this spec (you).
2. `vial_effect.h` and a pack SDK with the Ultracomb pilot built as a pack (other agent, VialFX).
3. Loader and dynamic slots in VialFX, then VialSynth (other agent). Host version `hosts` numbers set here.
4. VialLauncher 1.6: Effects entry, folder dropdown, catalog, host version check (me, after 2 exists with a real pack to test).
