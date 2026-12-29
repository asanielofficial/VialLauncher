// Settings and the tabbed Preferences window, in the style of Samplite Explorer.
// The window edits a copy; OK and Apply hand it back.
#pragma once

struct Prefs
{
    bool checkUpdates = true, rememberProduct = true, confirmUninstall = true, installDefaultPacks = true;
    classic::ThemeChoice appearance { "bevel", false, "green" }; // VialLauncher starts out green

    void load (juce::PropertiesFile& f)
    {
        checkUpdates     = f.getBoolValue ("checkUpdates", checkUpdates);
        rememberProduct  = f.getBoolValue ("rememberProduct", rememberProduct);
        confirmUninstall = f.getBoolValue ("confirmUninstall", confirmUninstall);
        installDefaultPacks = f.getBoolValue ("installDefaultPacks", installDefaultPacks);
        appearance.load (f);
    }

    void save (juce::PropertiesFile& f) const
    {
        f.setValue ("checkUpdates", checkUpdates);
        f.setValue ("rememberProduct", rememberProduct);
        f.setValue ("confirmUninstall", confirmUninstall);
        f.setValue ("installDefaultPacks", installDefaultPacks);
        appearance.save (f);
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

struct Callbacks
{
    std::function<void (const Prefs&)> apply;
    std::function<void()> close;
};

class Content : public juce::Component
{
public:
    Content (const Prefs& initial, Callbacks c)
        : prefs (initial), callbacks (std::move (c)),
          themesPage (prefs.appearance, { "VialSynth", "VialFX", "VialFX-Bundle" })
    {
        general.heading ("At startup");
        general.check ("Check for a new version of VialLauncher", prefs.checkUpdates);
        general.check ("Reopen the last selected product", prefs.rememberProduct);
        general.heading ("Installing");
        general.check ("Also install the Ultracomb effect pack with VialFX and VialSynth", prefs.installDefaultPacks);
        general.heading ("Uninstalling");
        general.check ("Ask before removing plugins", prefs.confirmUninstall);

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
        // Tall enough for the Themes tab, with its tab bar and the buttons below.
        setSize (460, juce::jmax (430, themesPage.getPreferredHeight() + 72));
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
    Page general;
    classic::ThemeTab themesPage;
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
