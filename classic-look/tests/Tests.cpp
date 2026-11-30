#include <classic_look/classic_look.h>
#include <iostream>

static int failures = 0;
#define CHECK(x) do { if (! (x)) { std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; ++failures; } } while (false)

static bool samePalette (const classic::Palette& a, const classic::Palette& b)
{
    std::vector<juce::Colour> x, y;
    classic::forEachColour (a, [&x] (const char*, juce::Colour c) { x.push_back (c); });
    classic::forEachColour (b, [&y] (const char*, juce::Colour c) { y.push_back (c); });
    return a.id == b.id && a.name == b.name && a.style == b.style && x == y;
}

static void testColours()
{
    using namespace classic;

    CHECK (colourChoices().front().id == "default");
    for (auto& t : themes())
        for (bool dark : { false, true })
        {
            CHECK (samePalette (makePalette (t.id, dark), find (t.id, dark)));
            CHECK (samePalette (makePalette (t.id, dark, "nonsense"), find (t.id, dark)));
            for (auto& c : colourChoices())
            {
                if (c.id == "default") continue;
                const auto p = makePalette (t.id, dark, c.id);
                const auto& base = find (t.id, dark);
                CHECK (p.selection == c.colour && p.face == base.face && p.window == base.window && p.text == base.text);
                CHECK (isDark (p) == dark);
                CHECK (contrastRatio (p.selection, p.selectionText) >= 4.5f);
                CHECK (juce::jmin (contrastRatio (p.titleText, p.title1), contrastRatio (p.titleText, p.title2)) >= 3.0f);
                for (auto member : { &Palette::title1, &Palette::title2, &Palette::border })
                    CHECK (std::abs (contrastRatio (p.*member, juce::Colours::black)
                                     / contrastRatio (base.*member, juce::Colours::black) - 1.0f) < 0.08f);
            }
        }

    Look look;
    look.applyTheme ("aero", true, "green");
    CHECK (pal().selection == juce::Colour (0xff3a7d32));
    CHECK (look.findColour (juce::PopupMenu::highlightedBackgroundColourId) == pal().selection);
    {
        Look second; // creating another Look keeps the current choice
        CHECK (pal().selection == juce::Colour (0xff3a7d32) && pal().id == "aero");
    }
    look.applyTheme ("aero", true);
    CHECK (samePalette (pal(), find ("aero", true)));
    look.applyTheme ("classic", false);
}

static void testCustomisation()
{
    using namespace classic;

    // themes.json must list the built-in colours
    std::vector<ColourChoice> builtIn (colourChoices().begin(), colourChoices().end());

    // themes.json must match the built-in palettes
    std::vector<Palette> light, dark;
    for (auto& t : themes (false)) light.push_back (t);
    for (auto& t : themes (true)) dark.push_back (t);
    const auto shipped = loadThemes (juce::File (THEMES_JSON));
    CHECK (shipped.wasOk());
    CHECK (colourChoices().size() == builtIn.size());
    for (size_t i = 0; i < builtIn.size(); ++i)
        CHECK (colourChoices()[i].id == builtIn[i].id && colourChoices()[i].name == builtIn[i].name
               && colourChoices()[i].colour == builtIn[i].colour);
    const auto json = juce::JSON::parse (juce::File (THEMES_JSON));
    CHECK (json["colours"].getArray() != nullptr && json["colours"].size() == (int) builtIn.size() - 1);
    CHECK (themes().size() == light.size());
    for (size_t i = 0; i < light.size(); ++i)
        CHECK (samePalette (light[i], themes (false)[i]) && samePalette (dark[i], themes (true)[i]));

    CHECK (loadThemes (juce::File (THEMES_JSON).getSiblingFile ("examples/plum.json")).wasOk());
    CHECK (contains ("plum"));
    light.push_back (find ("plum", false));

    // a bad file changes nothing
    for (auto* bad : { "{", "{}", R"({"themes":[{}]})", R"({"version":2,"themes":[]})",
                       R"({"themes":[{"id":"a","base":"nope"}]})", R"({"themes":[{"id":"a","style":"flat"}]})",
                       R"({"themes":[{"id":"a","light":{"fase":"#000000"}}]})",
                       R"({"themes":[{"id":"a","light":{"face":"red"}}]})", R"({"themes":[{"id":"a","light":5}]})",
                       R"({"themes":[{"id":"good"},{"id":"a","accent":"#12"}]})",
                       R"({"colours":5})", R"({"colours":[{"id":"default","value":"#000000"}]})",
                       R"({"colours":[{"id":"pink","value":"pink"}]})",
                       R"({"colours":[{"id":"pink","value":"#ff00aa"}],"themes":[{}]})" })
        CHECK (loadThemes (juce::String (bad)).failed());
    CHECK (themes().size() == light.size());
    CHECK (colourChoices().size() == builtIn.size());
    CHECK (loadThemes (juce::String (R"({"colours":[{"id":"pink","name":"Pink","value":"#c2185b"}]})")).wasOk());
    CHECK (colourChoices().size() == builtIn.size() + 1 && themes().size() == light.size());
    CHECK (makePalette ("luna", false, "pink").selection == juce::Colour (0xffc2185b));

    const auto* held = &find ("classic", false);
    CHECK (loadThemes (juce::String (R"({"themes":[
        {"id":"berry","name":"Berry","base":"aero","accent":"#7b2d8e","light":{"face":"#f4eef6"},"dark":{"selection":"#112233"}},
        {"id":"berry2","base":"berry","light":{"tooltip":"#80ff0000"}}]})")).wasOk());
    CHECK (themes().size() == light.size() + 2);
    CHECK (held == &find ("classic", false)); // references survive additions

    const auto berry = find ("berry", false);
    CHECK (berry.name == "Berry" && berry.style == Style::aero);
    CHECK (berry.face == juce::Colour (0xfff4eef6) && berry.window == find ("aero", false).window);
    CHECK (berry.selection == juce::Colour (0xff7b2d8e) && berry.selectionText == juce::Colours::white);
    CHECK (find ("berry", true).selection == juce::Colour (0xff112233));
    CHECK (find ("berry2", false).face == berry.face && find ("berry2", false).tooltip == juce::Colour (0x80ff0000));

    // loading the same id again overrides only what it names
    CHECK (loadThemes (juce::String (R"({"themes":[{"id":"berry","light":{"text":"#222222"}}]})")).wasOk());
    CHECK (themes().size() == light.size() + 2);
    CHECK (find ("berry", false).name == "Berry" && find ("berry", false).face == juce::Colour (0xfff4eef6));
    CHECK (find ("berry", false).text == juce::Colour (0xff222222));

    CHECK (std::abs (contrastRatio (juce::Colours::black, juce::Colours::white) - 21.0f) < 0.01f);
    CHECK (withAccent (find ("classic", false), juce::Colours::yellow).selectionText == juce::Colours::black);

    // a theme built in code
    auto mine = withAccent (find ("luna", false), juce::Colours::teal);
    mine.id = "mine";
    mine.name = "Mine";
    addTheme (mine, withAccent (find ("luna", true), juce::Colours::teal));
    CHECK (contains ("mine") && find ("mine", true).id == "mine" && find ("mine", true).name == "Mine");
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    using namespace classic;

    CHECK (themes (false).size() == themes (true).size());
    for (size_t i = 0; i < themes().size(); ++i)
    {
        CHECK (juce::String (themes (false)[i].id) == themes (true)[i].id);
        CHECK (! isDark (themes (false)[i]));
        CHECK (isDark (themes (true)[i]));
    }
    CHECK (juce::String (find ("nonsense", true).id) == "classic");

    {
        Look look;
        look.applyTheme ("aero", true);
        CHECK (juce::String (pal().id) == "aero" && isDark (pal()));
        CHECK (look.findColour (juce::Label::textColourId) == pal().text);

        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        apply (look, { "luna", false, "red" });
        CHECK (pal().selection == juce::Colour (0xffb03038));
        CHECK (juce::String (pal().id) == "luna" && ! isDark (pal()));

        juce::PopupMenu menu;
        addMenuItems (menu, { "luna", false }, 10, 100, 200);
        CHECK (menu.getNumItems() == 3);

        ThemeChoice edited { "aero", true, "teal" };
        ThemeTab tab (edited, { "kick.wav", "snare.wav", "pad_Am.wav" });
        tab.setSize (440, 320);
        CHECK (tab.getPreferredHeight() <= 350); // fits the apps' Preferences window
        CHECK (tab.createComponentSnapshot (tab.getLocalBounds()).isValid());
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    juce::TemporaryFile temp (".xml");
    {
        juce::PropertiesFile file (temp.getFile(), {});
        ThemeChoice { "luna", true, "purple" }.save (file);
        CHECK (file.saveIfNeeded());
    }
    juce::PropertiesFile file (temp.getFile(), {});
    ThemeChoice choice;
    choice.load (file);
    CHECK (choice == (ThemeChoice { "luna", true, "purple" }));

    CHECK (handleMenuCommand (10, choice, 10, 100, 200) && ! choice.darkMode);
    CHECK (handleMenuCommand (102, choice, 10, 100, 200) && choice.theme == "aero");
    CHECK (! handleMenuCommand (103, choice, 10, 100, 200));
    CHECK (handleMenuCommand (202, choice, 10, 100, 200) && choice.colour == "green");
    CHECK (! handleMenuCommand (207, choice, 10, 100, 200));
    CHECK (! handleMenuCommand (99, choice, 10, 100, 200));

    testColours();
    testCustomisation();
    {
        Look look;
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        ThemeChoice edited { "aero", true };
        // more than six themes: a drop-down instead of radio buttons
        while (themes().size() < 7)
        {
            auto extra = find ("classic", false);
            extra.id = extra.name = "extra" + juce::String ((int) themes().size());
            addTheme (extra, find ("classic", true));
        }
        ThemeTab crowded (edited);
        CHECK (crowded.getPreferredHeight() == 294);
        
        const int normalHeight = crowded.getPreferredHeight();
        metrics() = { 18.0f, 0.0f, 22, "Serif" };
        CHECK (juce::exactlyEqual (font().getHeight(), 18.0f) && font().getTypefaceName() == "Serif");
        CHECK (look.getDefaultScrollbarWidth() == 22);
        CHECK (ThemeTab (edited).getPreferredHeight() > normalHeight);
        metrics() = {};
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    std::cout << (failures == 0 ? "All tests passed\n" : "Tests failed\n");
    return failures == 0 ? 0 : 1;
}
