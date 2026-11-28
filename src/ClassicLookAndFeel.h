#pragma once
#include <JuceHeader.h>

// A Windows 95/98 style look, drawn the same way on every OS.
namespace classic {

const juce::Colour face { 0xffc0c0c0 }, light { 0xffffffff }, soft { 0xffdfdfdf }, shadow { 0xff808080 },
                   dark { 0xff000000 }, navy { 0xff000080 }, desktop { 0xff008080 };

inline juce::Font font (bool bold = false)
{
    // Tahoma/MS Sans Serif where present, otherwise the closest common sans.
    static const auto name = []
    {
        const auto all = juce::Font::findAllTypefaceNames();
        for (auto* n : { "MS Sans Serif", "Microsoft Sans Serif", "Tahoma", "DejaVu Sans", "Verdana" })
            if (all.contains (n)) return juce::String (n);
        return juce::Font::getDefaultSansSerifFontName();
    }();
    return juce::Font (name, 13.0f, bold ? juce::Font::bold : juce::Font::plain);
}

// The two-pixel 3D edge used by buttons (raised) and fields (sunken).
inline void bevel (juce::Graphics& g, juce::Rectangle<int> r, bool sunken)
{
    auto edge = [&g] (juce::Rectangle<int> a, juce::Colour topLeft, juce::Colour bottomRight)
    {
        g.setColour (topLeft);
        g.fillRect (a.getX(), a.getY(), a.getWidth(), 1);
        g.fillRect (a.getX(), a.getY(), 1, a.getHeight());
        g.setColour (bottomRight);
        g.fillRect (a.getX(), a.getBottom() - 1, a.getWidth(), 1);
        g.fillRect (a.getRight() - 1, a.getY(), 1, a.getHeight());
    };
    edge (r,             sunken ? shadow : light, sunken ? light : dark);
    edge (r.reduced (1), sunken ? dark : soft,    sunken ? soft : shadow);
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        using namespace juce;
        setColour (ResizableWindow::backgroundColourId, face);
        setColour (DocumentWindow::textColourId, light);
        setColour (Label::textColourId, dark);
        setColour (ToggleButton::textColourId, dark);
        setColour (TextButton::textColourOffId, dark);
        setColour (ListBox::backgroundColourId, light);
        setColour (ScrollBar::thumbColourId, face);
        setColour (ComboBox::textColourId, dark);
        setColour (PopupMenu::backgroundColourId, light);
        setColour (PopupMenu::textColourId, dark);
        setColour (PopupMenu::highlightedBackgroundColourId, navy);
        setColour (PopupMenu::highlightedTextColourId, light);
        setColour (AlertWindow::backgroundColourId, face);
        setColour (AlertWindow::textColourId, dark);
        setColour (AlertWindow::outlineColourId, dark);
    }

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
    {
        if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
        {
            auto copy = f;
            copy.setTypefaceName (font().getTypefaceName());
            return juce::Typeface::createSystemTypefaceFor (copy);
        }
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font(); }
    juce::Font getLabelFont (juce::Label& l) override             { return l.getFont(); }
    juce::Font getAlertWindowTitleFont() override                 { return font (true); }
    juce::Font getAlertWindowMessageFont() override               { return font(); }
    juce::Font getAlertWindowFont() override                      { return font(); }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool, bool down) override
    {
        g.fillAll (face);
        bevel (g, b.getLocalBounds(), down);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down) override
    {
        auto r = b.getLocalBounds().translated (down ? 1 : 0, down ? 1 : 0);
        g.setFont (font());
        if (! b.isEnabled())
        {
            g.setColour (light);
            g.drawText (b.getButtonText(), r.translated (1, 1), juce::Justification::centred);
        }
        g.setColour (b.isEnabled() ? dark : shadow);
        g.drawText (b.getButtonText(), r, juce::Justification::centred);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool, bool) override
    {
        juce::Rectangle<int> box (2, (b.getHeight() - 13) / 2, 13, 13);
        g.setColour (b.isEnabled() ? light : face);
        g.fillRect (box);
        bevel (g, box, true);
        if (b.getToggleState())
        {
            g.setColour (b.isEnabled() ? dark : shadow);
            const int x = box.getX() + 3, y = box.getY() + 5;
            for (int i = 0; i < 7; ++i)
                g.fillRect (x + i, y + (i < 3 ? i : 4 - i), 1, 3);
        }
        g.setColour (b.isEnabled() ? dark : shadow);
        g.setFont (font());
        g.drawText (b.getButtonText(), b.getLocalBounds().withTrimmedLeft (21), juce::Justification::centredLeft);
    }

    void drawProgressBar (juce::Graphics& g, juce::ProgressBar&, int w, int h, double value, const juce::String&) override
    {
        g.fillAll (face);
        bevel (g, { w, h }, true);
        g.setColour (navy);
        if (value >= 0.0 && value <= 1.0)   // the classic segmented blocks
        {
            const int end = 3 + juce::roundToInt (value * (w - 6));
            for (int x = 3; x < end; x += 10)
                g.fillRect (x, 3, juce::jmin (8, end - x), h - 6);
        }
        else
        {
            const int start = (int) (juce::Time::getMillisecondCounter() / 8 % (juce::uint32) juce::jmax (1, w - 36));
            for (int i = 0; i < 3; ++i)
                g.fillRect (3 + start + i * 10, 3, 8, h - 6);
        }
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override { return font(); }
    juce::Font getPopupMenuFont() override                { return font(); }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
    {
        g.setColour (box.isEnabled() ? light : face);
        g.fillRect (0, 0, w, h);
        bevel (g, { w, h }, true);

        juce::Rectangle<int> button (w - 18, 2, 16, h - 4);
        g.setColour (face);
        g.fillRect (button);
        bevel (g, button, false);
        const auto c = button.getCentre().toFloat();
        juce::Path arrow;
        arrow.addTriangle (c.x - 4.0f, c.y - 2.0f, c.x + 4.0f, c.y - 2.0f, c.x, c.y + 2.0f);
        g.setColour (box.isEnabled() ? dark : shadow);
        g.fillPath (arrow);
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (2, 1, box.getWidth() - 21, box.getHeight() - 2);
        label.setFont (font());
        label.setMinimumHorizontalScale (1.0f);
    }

    void drawPopupMenuBackground (juce::Graphics& g, int w, int h) override
    {
        g.fillAll (light);
        g.setColour (dark);
        g.drawRect (0, 0, w, h);
    }

    int getDefaultScrollbarWidth() override { return 16; }
    bool areScrollbarButtonsVisible() override { return true; }
    int getScrollbarButtonSize (juce::ScrollBar&) override { return 16; }

    void drawScrollbarButton (juce::Graphics& g, juce::ScrollBar&, int w, int h, int direction, bool, bool, bool down) override
    {
        g.fillAll (face);
        bevel (g, { w, h }, down);
        juce::Path p;
        p.addTriangle ((float) w * 0.5f, (float) h * 0.34f, (float) w * 0.72f, (float) h * 0.62f, (float) w * 0.28f, (float) h * 0.62f);
        p.applyTransform (juce::AffineTransform::rotation ((float) direction * juce::MathConstants<float>::halfPi,
                                                           (float) w * 0.5f, (float) h * 0.5f));
        g.setColour (dark);
        g.fillPath (p);
    }

    void drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                        int thumbStart, int thumbSize, bool, bool) override
    {
        g.setColour (soft);
        g.fillRect (x, y, w, h);
        const auto thumb = vertical ? juce::Rectangle<int> (x, thumbStart, w, thumbSize)
                                    : juce::Rectangle<int> (thumbStart, y, thumbSize, h);
        g.setColour (face);
        g.fillRect (thumb);
        bevel (g, thumb, false);
    }

    void drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g, int w, int h,
                                     int, int, const juce::Image*, bool) override
    {
        g.setGradientFill (juce::ColourGradient (window.isActiveWindow() ? navy : shadow, 0, 0,
                                                 window.isActiveWindow() ? juce::Colour (0xff1084d0) : juce::Colour (0xffb5b5b5),
                                                 (float) w, 0, false));
        g.fillRect (0, 0, w, h);
        g.setColour (light);
        g.setFont (font (true));
        g.drawText (window.getName(), 6, 0, w - 60, h, juce::Justification::centredLeft);
    }

    juce::Button* createDocumentWindowButton (int type) override
    {
        struct Caption : juce::Button
        {
            explicit Caption (int t) : juce::Button ("caption"), type (t) {}
            void paintButton (juce::Graphics& g, bool, bool down) override
            {
                auto r = getLocalBounds().reduced (1, 2);
                g.setColour (face);
                g.fillRect (r);
                bevel (g, r, down);
                g.setColour (dark);
                auto c = r.getCentre();
                if (type == juce::DocumentWindow::minimiseButton)
                    g.fillRect (c.x - 4, c.y + 3, 7, 2);
                else
                    for (float dx : { 0.0f, 1.0f })
                    {
                        g.drawLine ((float) c.x - 4 + dx, (float) c.y - 4, (float) c.x + 3 + dx, (float) c.y + 3, 1.2f);
                        g.drawLine ((float) c.x + 3 + dx, (float) c.y - 4, (float) c.x - 4 + dx, (float) c.y + 3, 1.2f);
                    }
            }
            int type;
        };
        return new Caption (type);
    }

    void drawResizableWindowBorder (juce::Graphics& g, int w, int h, const juce::BorderSize<int>&, juce::ResizableWindow&) override
    {
        bevel (g, { w, h }, false);
    }

    void drawAlertBox (juce::Graphics& g, juce::AlertWindow& a, const juce::Rectangle<int>& textArea, juce::TextLayout& layout) override
    {
        g.fillAll (face);
        bevel (g, a.getLocalBounds(), false);
        layout.draw (g, textArea.toFloat());
    }
};
}
