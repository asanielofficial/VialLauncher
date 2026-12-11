# Classic Look

The theming from [Samplite Explorer](https://github.com/asanielofficial/Samplite-Explorer) and
[VialLauncher](https://github.com/asanielofficial/VialLauncher) as one JUCE module.
Three independent settings, drawn the same on every OS:

- **Mode:** Light or Dark.
- **Theme:** Bevel, Gel or Glass.
- **Color:** Default, Teal, Green, Purple, Red, Orange or Graphite.


Works with JUCE 7 and 8.

![All 42 combinations of Mode, Theme and Color](../docs/images/juce-all-combinations.png)

## Add it to an app

Copy this folder into the project (or add it as a git submodule), then, after JUCE is available:

```cmake
add_subdirectory(classic-look/juce)   # the juce folder of this repository
target_link_libraries(MyApp PRIVATE classic::classic_look)
```

Apps using `juce_generate_juce_header` get it through `<JuceHeader.h>`. Otherwise:

```cpp
#include <classic_look/classic_look.h>
```

## Use it

```cpp
classic::Look look;           // lives as long as the application
classic::ThemeChoice choice;

juce::LookAndFeel::setDefaultLookAndFeel (&look);
choice.load (settingsFile);   // a juce::PropertiesFile
classic::apply (look, choice);

// in your menu
classic::addMenuItems (menu, choice, darkCmd, themeCmd, colourCmd);   // keep the id ranges apart
if (classic::handleMenuCommand (command, choice, darkCmd, themeCmd, colourCmd))
{
    classic::apply (look, choice);
    choice.save (settingsFile);
}

// in your Preferences window; getPreferredHeight() says how tall it needs to be
classic::ThemeTab themesPage { editedChoice, { "kick.wav", "snare.wav", "pad_Am.wav" } };
```

Set `juce::LookAndFeel::setDefaultLookAndFeel (nullptr)` before `look` is destroyed.
Components that cache colours should refresh them in `lookAndFeelChanged()`.
For custom painting use `classic::pal()`, `classic::bevel()`, `classic::raised()` and `classic::font()`.

## Color

`ThemeChoice::colour` is `"default"` or a colour id. Default keeps the theme's own colours. Any other choice
sets the selection, selected text and waveform, and gives title bars, field borders and (in gel and glass)
button accents the new hue at their old lightness. Backgrounds and normal text do not change, nor does
Gel's orange hover ring or the red close button.

Add your own with `classic::addColourChoice ({ "pink", "Pink", juce::Colour (0xffc2185b) })`, or in a theme file:

```json
{ "colours": [ { "id": "pink", "name": "Pink", "value": "#c2185b" } ] }
```

For custom painting of a specific combination, use `classic::makePalette (theme, darkMode, colour)`.

## Customise

Do this at startup, before creating windows and before `classic::apply`, so a saved custom theme is found.

### Themes from a file

```cpp
const auto result = classic::loadThemes (themeFile);   // a juce::File or JSON text
if (result.failed())
    DBG (result.getErrorMessage());                    // nothing was changed
```

[spec/examples/plum.json](../spec/examples/plum.json) is a complete file. Only the `id` is required:

| Key | Meaning |
|---|---|
| `id` | Saved in settings. An existing id (such as `gel`) changes that theme. |
| `name` | Shown in menus and Preferences |
| `base` | Theme to start from. Default: the same id if it exists, else `bevel`. |
| `style` | `bevel`, `gel` or `glass` |
| `accent` | Sets `selection`, `selectionText` and `wave` from one colour, for both modes or inside one |
| `light`, `dark` | Colours by token name, `#rrggbb` or `#aarrggbb`. These win over `accent`. |

Unknown colour names and malformed values are reported, so typos do not pass silently.

### Themes in code

```cpp
auto light = classic::withAccent (classic::find ("gel", false), juce::Colours::teal);
light.id = "teal";
light.name = "Teal";
classic::addTheme (light, classic::withAccent (classic::find ("gel", true), juce::Colours::teal));
```

### Fonts and sizes

```cpp
classic::metrics().fontSize = 15.0f;
classic::metrics().typeface = "Verdana";
classic::metrics().cornerSize = 0.0f;       // square buttons in gel and glass
classic::metrics().scrollbarWidth = 14;
```

Set these before creating `classic::Look`. Control heights in your own layouts do not scale with the font.

### Colour tokens

17 required: `face, window, text, light, shadow, dark, edge, border, selection, selectionText, title1, title2,
titleText, wave, buttonTop, buttonBottom, hover`.

9 optional, which otherwise follow the style and mode: `buttonOutline, hoverTop, hoverBottom, closeButton,
titleButton, titleGlyph, tooltip, tooltipText, tooltipOutline`. A button or title colour has no effect in a
style that does not use it.

`classic::contrastRatio (a, b)` checks readability; 4.5 is the usual minimum for text.

### Notes

- Reserve one menu id per theme from `themeCmd` and one per colour from `colourCmd`.
- With more than six themes, `ThemeTab` shows a drop-down instead of radio buttons.
- After changing themes while running, call `classic::apply` again. Themes cannot be removed.

## Moving an existing app over

1. Delete its `ClassicLook.h` and replace `#include "ClassicLook.h"` as above. `namespace classic`,
   `Look`, `Palette`, `pal()` and the drawing helpers keep their names.
   `Palette::id` and `name` are `juce::String` since 1.1.
2. Optionally replace the app's `ThemeSample` and Themes page with `classic::ThemeTab`, and the theme
   menu code with `addMenuItems` / `handleMenuCommand`.
3. Saved settings carry over: `theme` and `darkMode` are unchanged, and the new `colour` key starts as `default`.
4. To offer Color, use `ThemeTab` and `addMenuItems`; an app's own Themes page and menu will not show it.
   Store the `colour` value with the app's other settings, and pass it as the third argument of `applyTheme`.

## Other toolkits

[spec/THEMING.md](../spec/THEMING.md) describes the same theming for any toolkit, with values in [spec/themes.json](../spec/themes.json). The repository also has ports for other frameworks: see the [root README](../README.md).

## Tests

```sh
cd juce
cmake -B build            # add -DJUCE_DIR=<checkout> to use a local JUCE
cmake --build build
ctest --test-dir build
```

MIT. See the [LICENSE](../LICENSE).

## Effects: gradients and overlays

Each style has default gloss, highlight, glow and sheen strengths, and a theme file can override them:

```json
{ "themes": [ { "id": "plum", "base": "glass", "effects": { "gloss": 0.55, "windowSheen": 0.3 } } ] }
```

`classic::effectsOf (palette)` returns the values in use. Window bodies you paint yourself can pick up the
gradient and reflection with `classic::paintWindowOverlay (g, bounds)` after filling with `classic::pal().face`;
`classic::paintCaption (g, bounds, palette, active)` draws a caption bar. See `spec/THEMING.md`, section 4, for
every effect.
