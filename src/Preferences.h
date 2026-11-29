// Settings and the tabbed Preferences window, in the style of Samplite Explorer.
// The window edits a copy; OK and Apply hand it back.
#pragma once
#include "ClassicLook.h"

struct Prefs
{
    bool checkUpdates = true, rememberProduct = true, confirmUninstall = true, darkMode = false;
    juce::String theme { "classic" };

    void load (juce::PropertiesFile& f)
    {
        checkUpdates     = f.getBoolValue ("checkUpdates", checkUpdates);
        rememberProduct  = f.getBoolValue ("rememberProduct", rememberProduct);
        confirmUninstall = f.getBoolValue ("confirmUninstall", confirmUninstall);
        darkMode         = f.getBoolValue ("darkMode", darkMode);
        theme            = f.getValue ("theme", theme);
    }

    void save (juce::PropertiesFile& f) const
    {
        f.setValue ("checkUpdates", checkUpdates);
        f.setValue ("rememberProduct", rememberProduct);
        f.setValue ("confirmUninstall", confirmUninstall);
        f.setValue ("darkMode", darkMode);
        f.setValue ("theme", theme);
        f.saveIfNeeded();
    }
};

namespace preferences
{
// A tab page: rows stacked from the top.
class Page : public juce::Component
{
public:
    void heading (const juce::String& text)
    {
        auto* l = static_cast<juce::Label*> (add (new juce::Label ({}, text), 22));
        l->setFont (classic::font (true));
    }

    void check (const juce::String& text, bool& value)
    {
        auto* b = static_cast<juce::ToggleButton*> (add (new juce::ToggleButton (text), 22));
        b->setToggleState (value, juce::dontSendNotification);
        b->onClick = [b, &value] { value = b->getToggleState(); };
    }

    juce::Component* add (juce::Component* c, int height)
    {
        rows.add (c);
        heights.add (height);
        addAndMakeVisible (c);
        return c;
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 10);
        for (int i = 0; i < rows.size(); ++i)
        {
            rows[i]->setBounds (r.removeFromTop (heights[i]));
            r.removeFromTop (2);
        }
    }

private:
    juce::OwnedArray<juce::Component> rows;
    juce::Array<int> heights;
};

// A miniature window drawn in the theme being considered.
class ThemeSample : public juce::Component
{
public:
    juce::String theme;
    bool dark = false;

    void paint (juce::Graphics& g) override
    {
        const auto* p = &classic::find (theme, dark);

        auto r = getLocalBounds();
        g.setColour (p->face);
        g.fillRect (r);
        auto title = r.removeFromTop (22);
        g.setGradientFill (p->style == classic::Style::bevel
                               ? juce::ColourGradient::horizontal (p->title1, 0.0f, p->title2, (float) getWidth())
                               : juce::ColourGradient::vertical (p->title1, 0.0f, p->title2, 22.0f));
        g.fillRect (title);
        g.setFont (classic::font (true));
        g.setColour (p->titleText);
        g.drawText ("Sample window", title.reduced (6, 0), juce::Justification::centredLeft);

        r.reduce (8, 8);
        auto bottom = r.removeFromBottom (24);
        g.setColour (p->window);
        g.fillRect (r);
        classic::bevel (g, r, true, *p);
        auto list = r.reduced (3);
        g.setFont (classic::font());
        for (int i = 0; i < 3 && list.getHeight() >= 16; ++i)
        {
            auto row = list.removeFromTop (16);
            if (i == 1) { g.setColour (p->selection); g.fillRect (row); }
            g.setColour (i == 1 ? p->selectionText : p->text);
            g.drawText (juce::StringArray { "VialSynth", "VialFX", "VialFX-Bundle" }[i], row.reduced (4, 0),
                        juce::Justification::centredLeft);
        }
        const auto button = bottom.withTrimmedTop (4).removeFromLeft (70);
        classic::raised (g, button, false, false, *p);
        g.setColour (p->text);
        g.drawText ("Button", button, juce::Justification::centred);
    }
};

struct Callbacks
{
    std::function<void (const Prefs&)> apply;
    std::function<void()> close;
};

class Content : public juce::Component
{
public:
    Content (const Prefs& initial, Callbacks c) : prefs (initial), callbacks (std::move (c))
    {
        general.heading ("At startup");
        general.check ("Check for a new version of VialLauncher", prefs.checkUpdates);
        general.check ("Reopen the last selected product", prefs.rememberProduct);
        general.heading ("Uninstalling");
        general.check ("Ask before removing plugins", prefs.confirmUninstall);

        themesPage.heading ("Mode");
        for (bool dark : { false, true })
        {
            auto* b = static_cast<juce::ToggleButton*> (themesPage.add (new juce::ToggleButton (dark ? "Dark" : "Light"), 22));
            b->setRadioGroupId (2);
            b->setToggleState (prefs.darkMode == dark, juce::dontSendNotification);
            b->onClick = [this, dark] { prefs.darkMode = dark; sample->dark = dark; sample->repaint(); };
        }
        themesPage.heading ("Theme");
        for (auto& t : classic::themes())
        {
            auto* b = static_cast<juce::ToggleButton*> (themesPage.add (new juce::ToggleButton (t.name), 22));
            b->setRadioGroupId (1);
            b->setToggleState (prefs.theme == t.id, juce::dontSendNotification);
            const juce::String id (t.id);
            b->onClick = [this, id] { prefs.theme = id; sample->theme = id; sample->repaint(); };
        }
        sample = new ThemeSample();
        sample->theme = prefs.theme;
        sample->dark = prefs.darkMode;
        themesPage.add (sample, 130);

        const auto face = classic::pal().face;
        tabs.addTab ("General", face, &general, false);
        tabs.addTab ("Themes", face, &themesPage, false);
        tabs.setTabBarDepth (24);
        tabs.setOutline (0);
        addAndMakeVisible (tabs);

        for (auto* b : { &ok, &cancel, &applyButton }) addAndMakeVisible (b);
        ok.onClick = [this] { callbacks.apply (prefs); callbacks.close(); };
        cancel.onClick = [this] { callbacks.close(); };
        applyButton.onClick = [this] { callbacks.apply (prefs); };
        setSize (460, 430);
    }

    void paint (juce::Graphics& g) override { g.fillAll (classic::pal().face); }

    void lookAndFeelChanged() override
    {
        for (int i = 0; i < tabs.getNumTabs(); ++i) tabs.setTabBackgroundColour (i, classic::pal().face);
        repaint();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto buttons = r.removeFromBottom (32).withTrimmedTop (8);
        applyButton.setBounds (buttons.removeFromRight (80));
        buttons.removeFromRight (6);
        cancel.setBounds (buttons.removeFromRight (80));
        buttons.removeFromRight (6);
        ok.setBounds (buttons.removeFromRight (80));
        tabs.setBounds (r);
    }

private:
    Prefs prefs;
    Callbacks callbacks;
    Page general, themesPage;
    ThemeSample* sample = nullptr;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextButton ok { "OK" }, cancel { "Cancel" }, applyButton { "Apply" };
};

class Window : public juce::DocumentWindow
{
public:
    Window (const Prefs& prefs, Callbacks callbacks, juce::Component& centreOn)
        : juce::DocumentWindow ("Preferences", classic::pal().face, closeButton), close (callbacks.close)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (22);
        setTitleBarTextCentred (false);
        setContentOwned (new Content (prefs, std::move (callbacks)), true);
        centreAroundComponent (&centreOn, getWidth(), getHeight());
        setVisible (true);
        enterModalState (true);
    }

    void closeButtonPressed() override { close(); }
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        close();
        return true;
    }
    void lookAndFeelChanged() override
    {
        juce::DocumentWindow::lookAndFeelChanged();
        setBackgroundColour (classic::pal().face);
    }

private:
    std::function<void()> close;
};
} // namespace preferences
