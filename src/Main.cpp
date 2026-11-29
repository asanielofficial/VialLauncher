#include "Core.h"
#include "ClassicLook.h"
#include "Preferences.h"
#include "Elevate.h"

#ifndef _WIN32
 #include <sys/stat.h>
#endif

using namespace juce;
using namespace vial;

static File dataFolder()
{
    auto base = File::getSpecialLocation (File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");
   #endif
    return base.getChildFile ("VialLauncher");
}

struct Target { String plugin, format; File path, old; }; // old: where it is now, if it has to move

static const char* const doneMarker = "viallauncher-done:";

// Runs the operations with administrator rights, after the system's own prompt.
// Returns how many succeeded, or -1 if permission was not given.
static int applyAsAdmin (const std::vector<FileOp>& ops, const File& temp)
{
    const auto plan = temp.getChildFile ("plan.json");
    if (! writePlan (plan, ops)) return -1;
    auto exe = File::getSpecialLocation (File::currentExecutableFile).getFullPathName();

   #if JUCE_WINDOWS
    const auto code = runWithUac (exe.toWideCharPointer(), plan.getFullPathName().toWideCharPointer());
    return code >= helperExitBase ? (int) code - helperExitBase : -1;
   #else
    StringArray command;
   #if JUCE_MAC
    auto quoted = [] (const String& s) { return "'" + s.replace ("'", "'\\''") + "'"; };
    const auto shell = quoted (exe) + " --apply " + quoted (plan.getFullPathName());
    command = { "/usr/bin/osascript", "-e", "do shell script \"" + shell.replace ("\\", "\\\\").replace ("\"", "\\\"")
                                             + "\" with administrator privileges" };
   #else
    // Inside an AppImage the program has to be started through the AppImage file itself.
    exe = SystemStats::getEnvironmentVariable ("APPIMAGE", exe);
    command = { "pkexec", exe, "--apply", plan.getFullPathName() };
   #endif
    ChildProcess process;
    if (! process.start (command)) return -1;
    const auto output = process.readAllProcessOutput();
    return output.contains (doneMarker) ? output.fromLastOccurrenceOf (doneMarker, false, false).getIntValue() : -1;
   #endif
}

// Downloads, installs and removes on a background thread so the window stays responsive.
class InstallJob : public Thread
{
public:
    InstallJob (Product p, Release r, std::vector<Target> t, bool removing, Manifest& m)
        : Thread ("install"), product (std::move (p)), release (std::move (r)), targets (std::move (t)),
          remove (removing), manifest (m) {}
    ~InstallJob() override { stopThread (30000); }

    std::function<void (String, double)> onProgress;
    std::function<void (Result)> onDone;
    std::atomic<bool> applying { false }; // files are being changed: do not quit now

    void run() override
    {
        const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallauncher", "");
        const auto result = work (temp);
        applying = false;
        temp.deleteRecursively();
        MessageManager::callAsync ([done = onDone, result] { done (result); });
    }

private:
    struct Step { FileOp op; Target target; int dependsOn = -1; bool done = false; };

    void report (const String& text, double value)
    {
        MessageManager::callAsync ([f = onProgress, text, value] { f (text, value); });
    }

    Result work (const File& temp)
    {
        if (temp.createDirectory().failed()) return Result::fail ("Cannot create a temporary folder.");

        std::vector<Step> steps;
        if (remove)
        {
            for (auto& t : targets)
                if (const auto* item = manifest.find (product.id, t.plugin, t.format))
                    steps.push_back ({ { {}, item->path, {} }, t });
        }
        else
        {
            const auto result = prepare (temp, steps);
            if (result.failed()) return result;
        }

        applying = true;
        report (remove ? "Removing..." : "Installing...", -1.0);
        return apply (temp, steps);
    }

    // Downloads and unpacks everything before anything on disk is changed.
    Result prepare (const File& temp, std::vector<Step>& steps)
    {
        std::map<String, File> unpacked; // asset name -> folder, so shared archives download once

        for (auto& target : targets)
        {
            const auto* asset = findAsset (release, product, currentOs(), target.format);
            if (asset == nullptr)
                return Result::fail ("This release has no " + formatLabel (target.format) + " download for this system.");

            if (unpacked.count (asset->name) == 0)
            {
                const auto archive = temp.getChildFile (File::createLegalFileName (asset->name));
                int last = -1;
                auto result = download (*asset, product, archive, [&] (double v)
                {
                    const int percent = (int) (v * 100.0);
                    if (percent != last) { last = percent; report ("Downloading " + asset->name, v); }
                    return ! threadShouldExit();
                });
                if (result.failed()) return result;

                report ("Unpacking " + asset->name, -1.0);
                const auto folder = temp.getChildFile ("unpacked" + String ((int) unpacked.size()));
                result = extractArchive (archive, folder);
                if (result.failed()) return result;
                unpacked[asset->name] = folder;
            }

            if (threadShouldExit()) return Result::fail ("Cancelled.");

            const auto name = itemFileName (target.plugin, target.format, currentOs());
            const auto source = findItem (unpacked[asset->name], name);
            if (source == File()) return Result::fail (name + " is not in the download.");

            steps.push_back ({ { source, target.path, {} }, target });
            if (target.old != File() && target.old != target.path && target.old.exists())
                steps.push_back ({ { {}, target.old, target.path }, target, (int) steps.size() - 1 });
        }
        return Result::ok();
    }

    // Three passes so there is at most one password or UAC prompt, and an old copy
    // is only removed once its replacement is in place.
    Result apply (const File& temp, std::vector<Step>& steps)
    {
        std::vector<bool> admin;
        for (auto& s : steps) admin.push_back (needsAdmin (s.op));

        for (size_t i = 0; i < steps.size(); ++i)
            if (! admin[i] && steps[i].dependsOn < 0)
            {
                const auto result = applyOp (steps[i].op);
                if (result.failed()) return result;
                const auto recorded = record (steps[i]);
                if (recorded.failed()) return recorded;
            }

        std::vector<FileOp> ops;
        std::vector<size_t> index;
        for (size_t i = 0; i < steps.size(); ++i)
            if (admin[i]) { ops.push_back (steps[i].op); index.push_back (i); }

        if (! ops.empty())
        {
            report ("Waiting for administrator permission...", -1.0);
            const int done = applyAsAdmin (ops, temp);
            if (done < 0)
                return Result::fail ("Administrator permission was not given. Choose a user folder to avoid it.");
            for (int i = 0; i < jmin (done, (int) index.size()); ++i)
            {
                const auto recorded = record (steps[index[(size_t) i]]);
                if (recorded.failed()) return recorded;
            }
            if (done < (int) ops.size())
                return Result::fail ("Could not change " + ops[(size_t) done].target.getFileName() + ". Close your DAW and try again.");
        }

        for (size_t i = 0; i < steps.size(); ++i)
            if (! admin[i] && steps[i].dependsOn >= 0 && steps[(size_t) steps[i].dependsOn].done)
            {
                const auto result = applyOp (steps[i].op);
                if (result.failed()) return result;
            }
        return Result::ok();
    }

    Result record (Step& step)
    {
        step.done = true;
        const auto& t = step.target;
        bool saved = true;
        if (step.op.source != File())
            saved = manifest.put ({ product.id, t.plugin, t.format, release.version, step.op.target });
        else if (remove)
            saved = manifest.remove (product.id, t.plugin, t.format);
        return saved ? Result::ok() : Result::fail ("Files changed, but the install record could not be saved.");
    }

    Product product;
    Release release;
    std::vector<Target> targets;
    bool remove;
    Manifest& manifest; // the UI does not touch it while a job runs
};

class CheckJob : public Thread
{
public:
    explicit CheckJob (File f) : Thread ("check"), localFolder (std::move (f)) {}
    ~CheckJob() override { stopThread (60000); }

    std::function<void (int, Release, String)> onResult;

    void run() override
    {
        for (int i = 0; i < (int) catalog().size() && ! threadShouldExit(); ++i)
        {
            const auto& product = catalog()[(size_t) i];
            Release release;
            String error;
            if (localFolder != File())   // --releases <folder>: offline testing
                parseRelease (localFolder.getChildFile (product.repo + ".json").loadFileAsString(), release, error);
            else
            {
                const auto result = fetchLatestRelease (product.repo, release);
                if (result.failed()) error = result.getErrorMessage();
            }
            MessageManager::callAsync ([f = onResult, i, release, error] { f (i, release, error); });
        }
    }
    File localFolder;
};

// Asks GitHub once, at startup, whether there is a newer VialLauncher.
class SelfUpdateJob : public Thread
{
public:
    explicit SelfUpdateJob (File f) : Thread ("self update"), localFolder (std::move (f)) {}
    ~SelfUpdateJob() override { stopThread (30000); }

    std::function<void (String)> onNewer;

    void run() override
    {
        Release release;
        String error;
        if (localFolder != File())
            parseRelease (localFolder.getChildFile (String (launcherRepo) + ".json").loadFileAsString(), release, error);
        else if (fetchLatestRelease (launcherRepo, release).failed())
            return; // offline or nothing published: starting the program should not nag

        if (isNewerVersion (release.version, JUCE_APPLICATION_VERSION_STRING))
            MessageManager::callAsync ([f = onNewer, version = release.version] { f (version); });
    }

private:
    File localFolder;
};

//==============================================================================
class MainView : public Component, private ListBoxModel, private MenuBarModel
{
public:
    bool isChangingFiles() const { return job != nullptr && job->applying; }

    MainView (File releases, classic::Look& lookToUse) : look (lookToUse), manifest (dataFolder().getChildFile ("installed.json")),
                                        settings (dataFolder().getChildFile ("folders.json")), checker (releases), selfUpdate (releases)
    {
        PropertiesFile::Options options;
        options.applicationName = "settings";
        preferenceFile = std::make_unique<PropertiesFile> (dataFolder().getChildFile ("settings.xml"), options);
        prefs.load (*preferenceFile);
        look.applyTheme (prefs.theme, prefs.darkMode);

        menu.setModel (this);
        addAndMakeVisible (menu);
        setWantsKeyboardFocus (true);

        list.setModel (this);
        list.setRowHeight (36);
        list.getViewport()->setScrollBarThickness (16);
        addAndMakeVisible (list);

        for (auto* l : { &title, &info, &formatsLabel, &pluginsLabel, &status })
        {
            l->setFont (classic::font (l == &title));
            l->setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (l);
        }
        formatsLabel.setText ("Formats:", dontSendNotification);
        pluginsLabel.setText ("Plugins:", dontSendNotification);

        pluginView.setViewedComponent (&pluginPanel, false);
        pluginView.setScrollBarsShown (true, false);
        pluginView.setScrollBarThickness (16);
        addAndMakeVisible (pluginView);

        for (auto* b : { &selectAll, &selectNone, &refresh, &installButton, &removeButton })
            addAndMakeVisible (b);
        addAndMakeVisible (progressBar);
        progressBar.setPercentageDisplay (false);
        progressBar.setVisible (false);

        selectAll.onClick    = [this] { for (auto* t : pluginToggles) t->setToggleState (true, dontSendNotification); update(); };
        selectNone.onClick   = [this] { for (auto* t : pluginToggles) t->setToggleState (false, dontSendNotification); update(); };
        refresh.onClick      = [this] { check(); };
        installButton.onClick = [this] { confirmInstall(); };
        removeButton.onClick  = [this] { confirmRemove(); };

        var saved;
        if (JSON::parse (settings.loadFileAsString(), saved).wasOk() && saved.isObject())
            for (auto& p : saved.getDynamicObject()->getProperties())
                if (File::isAbsolutePath (p.value.toString()))
                    folders[p.name.toString()] = File (p.value.toString());

        releaseList.resize (catalog().size());
        errors.resize (catalog().size());
        checker.onResult = [safe = SafePointer<MainView> (this)] (int i, Release r, String e)
        {
            if (safe == nullptr) return;
            safe->releaseList[(size_t) i] = r;
            safe->errors[(size_t) i] = e;
            safe->list.updateContent();
            safe->list.repaint();
            if (i == safe->selected) safe->update();
        };

        selfUpdate.onNewer = [safe = SafePointer<MainView> (this)] (String version)
        {
            if (safe != nullptr) safe->offerUpdate (version);
        };

        setSize (660, 582);
        list.selectRow (prefs.rememberProduct ? jlimit (0, (int) catalog().size() - 1,
                                                       preferenceFile->getIntValue ("lastProduct", 0)) : 0);
        if (! manifest.isReadable())
            status.setText ("installed.json is damaged. Fix or delete it before installing.", dontSendNotification);
        check();
        if (prefs.checkUpdates)
            selfUpdate.startThread();
        sendLookAndFeelChange(); // pick up the saved theme's colours
    }

    ~MainView() override
    {
        preferencesWindow.reset();
        menu.setModel (nullptr);
        preferenceFile->setValue ("lastProduct", selected);
        preferenceFile->saveIfNeeded();
    }

    bool keyPressed (const KeyPress& key) override
    {
        if (key != KeyPress (',', ModifierKeys::commandModifier, 0)) return false;
        openPreferences();
        return true;
    }

    void lookAndFeelChanged() override
    {
        for (auto* box : folderBoxes) box->sendLookAndFeelChange();
        repaint();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (classic::pal().face);
        for (auto* c : { (Component*) &list, (Component*) &pluginView })
        {
            g.setColour (classic::pal().window);
            g.fillRect (c->getBounds().expanded (2));
            classic::bevel (g, c->getBounds().expanded (2), true);
        }
        classic::bevel (g, status.getBounds(), true);
        g.setColour (classic::pal().shadow);
        g.fillRect (0, menu.getBottom(), getWidth(), 1);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        menu.setBounds (bounds.removeFromTop (21));
        auto area = bounds.reduced (8);
        status.setBounds (area.removeFromBottom (22));
        area.removeFromBottom (6);
        auto buttons = area.removeFromBottom (25);
        refresh.setBounds (buttons.removeFromLeft (90));
        installButton.setBounds (buttons.removeFromRight (110));
        buttons.removeFromRight (6);
        removeButton.setBounds (buttons.removeFromRight (90));
        area.removeFromBottom (6);
        progressBar.setBounds (area.removeFromBottom (18));
        area.removeFromBottom (6);

        list.setBounds (area.removeFromLeft (180).reduced (2));
        area.removeFromLeft (10);
        title.setBounds (area.removeFromTop (20));
        info.setBounds (area.removeFromTop (20));
        auto row = area.removeFromTop (24);
        formatsLabel.setBounds (row.removeFromLeft (70));
        for (auto* t : formatToggles) t->setBounds (row.removeFromLeft (72));
        row = area.removeFromTop (26);
        pluginsLabel.setBounds (row.removeFromLeft (70));
        selectNone.setBounds (row.removeFromRight (90).reduced (0, 2));
        row.removeFromRight (6);
        selectAll.setBounds (row.removeFromRight (90).reduced (0, 2));

        auto folderArea = area.removeFromBottom (folderBoxes.size() * 26);
        for (int i = 0; i < folderBoxes.size(); ++i)
        {
            auto line = folderArea.removeFromTop (26).reduced (0, 2);
            folderLabels[i]->setBounds (line.removeFromLeft (52));
            folderBoxes[i]->setBounds (line);
        }
        area.removeFromBottom (6);
        pluginView.setBounds (area.reduced (2));

        const int width = pluginView.getWidth() - 16;
        pluginPanel.setSize (width, pluginToggles.size() * 20 + 4);
        for (int i = 0; i < pluginToggles.size(); ++i)
            pluginToggles[i]->setBounds (4, 2 + i * 20, width - 8, 20);
    }

private:
    int getNumRows() override { return (int) catalog().size(); }

    void paintListBoxItem (int row, Graphics& g, int w, int h, bool isSelected) override
    {
        if (row < 0 || row >= getNumRows()) return;
        const auto& colours = classic::pal();
        g.fillAll (isSelected ? colours.selection : colours.window);
        g.setColour (isSelected ? colours.selectionText : colours.text);
        g.setFont (classic::font (true));
        g.drawText (catalog()[(size_t) row].name, 6, 2, w - 8, h / 2, Justification::centredLeft);
        g.setFont (classic::font());
        const auto version = releaseList[(size_t) row].version;
        g.drawText (version.isNotEmpty() ? "Latest: " + version : errors[(size_t) row].isNotEmpty() ? "Unavailable" : "Checking...",
                    6, h / 2 - 1, w - 8, h / 2, Justification::centredLeft);
    }

    void selectedRowsChanged (int row) override
    {
        if (row < 0 || job != nullptr) return;
        selected = row;
        const auto& p = product();

        formatToggles.clear();
        for (auto& f : p.formats (currentOs()))
        {
            auto* t = formatToggles.add (new ToggleButton (formatLabel (f)));
            t->setComponentID (f);
            t->setToggleState (f == "vst3", dontSendNotification); // others are opt-in
            t->onClick = [this] { update(); };
            addAndMakeVisible (t);
        }
        buildFolderBoxes();
        pluginToggles.clear();
        for (auto& name : p.plugins)
        {
            auto* t = pluginToggles.add (new ToggleButton (name));
            t->setComponentID (name);
            t->setToggleState (true, dontSendNotification);
            t->onClick = [this] { update(); };
            pluginPanel.addAndMakeVisible (t);
        }
        resized();
        repaint(); // the sunken borders move with the number of folder rows
        update();
    }

    enum { refreshCmd = 1, quitCmd, darkCmd, prefsCmd, aboutCmd, themeCmd = 100 };

    StringArray getMenuBarNames() override { return { "File", "Options", "Help" }; }

    PopupMenu getMenuForIndex (int index, const String&) override
    {
        PopupMenu m;
        if (index == 0)
        {
            m.addItem (refreshCmd, "Refresh", job == nullptr);
            m.addSeparator();
            m.addItem (quitCmd, "Exit");
        }
        else if (index == 1)
        {
            PopupMenu themeMenu;
            for (int i = 0; i < (int) classic::themes().size(); ++i)
                themeMenu.addItem (themeCmd + i, classic::themes()[(size_t) i].name, true,
                                   prefs.theme == classic::themes()[(size_t) i].id);
            m.addItem (darkCmd, "Dark Mode", true, prefs.darkMode);
            m.addSubMenu ("Theme", themeMenu);
            m.addItem (prefsCmd, "Preferences...   Ctrl+,");
        }
        else m.addItem (aboutCmd, "About...");
        return m;
    }

    void menuItemSelected (int command, int) override
    {
        auto next = prefs;
        if (command == refreshCmd) check();
        else if (command == quitCmd) JUCEApplication::getInstance()->systemRequestedQuit();
        else if (command == prefsCmd) openPreferences();
        else if (command == darkCmd) { next.darkMode = ! next.darkMode; applyPreferences (next); }
        else if (command >= themeCmd && command < themeCmd + (int) classic::themes().size())
        {
            next.theme = classic::themes()[(size_t) (command - themeCmd)].id;
            applyPreferences (next);
        }
        else if (command == aboutCmd)
            AlertWindow::showAsync (MessageBoxOptions().withTitle ("About")
                                        .withMessage ("VialLauncher " JUCE_APPLICATION_VERSION_STRING
                                                      "\n\nInstalls and updates VialSynth, VialFX and VialFX-Bundle.\nGPLv3.")
                                        .withButton ("OK").withAssociatedComponent (this), nullptr);
    }

    void applyPreferences (const Prefs& next)
    {
        const bool themeChanged = next.theme != prefs.theme || next.darkMode != prefs.darkMode;
        prefs = next;
        prefs.save (*preferenceFile);
        if (! themeChanged) return;

        look.applyTheme (prefs.theme, prefs.darkMode);
        auto& desktop = Desktop::getInstance();
        for (int i = desktop.getNumComponents(); --i >= 0;)
        {
            desktop.getComponent (i)->sendLookAndFeelChange();
            desktop.getComponent (i)->repaint();
        }
    }

    void openPreferences()
    {
        if (preferencesWindow != nullptr) { preferencesWindow->toFront (true); return; }

        preferences::Callbacks callbacks;
        SafePointer<MainView> safe (this);
        callbacks.apply = [safe] (const Prefs& p) { if (safe != nullptr) safe->applyPreferences (p); };
        callbacks.close = [safe] // later, so the window is not deleted from inside its own button
        {
            MessageManager::callAsync ([safe]
            {
                if (safe == nullptr) return;
                safe->preferencesWindow.reset();
                if (auto* top = safe->getTopLevelComponent()) top->toFront (true);
                safe->grabKeyboardFocus();
            });
        };
        preferencesWindow = std::make_unique<preferences::Window> (prefs, std::move (callbacks), *this);
    }

    const Product& product() const { return catalog()[(size_t) selected]; }

    File folderFor (const String& format) const
    {
        const auto found = folders.find (format);
        return found != folders.end() ? found->second : systemPluginFolder (format);
    }

    enum { sharedId = 1, userId, customId, browseId };

    void buildFolderBoxes()
    {
        folderBoxes.clear();
        folderLabels.clear();
        for (auto& format : product().formats (currentOs()))
        {
            auto* label = folderLabels.add (new Label ({}, formatLabel (format) + ":"));
            label->setFont (classic::font());
            label->setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (label);

            auto* box = folderBoxes.add (new ComboBox());
            box->setComponentID (format);
            fillFolderBox (*box);
            box->onChange = [this, box] { folderChosen (*box); };
            addAndMakeVisible (box);
        }
    }

    void fillFolderBox (ComboBox& box)
    {
        const auto format = box.getComponentID();
        auto text = [] (const String& kind, const File& f)
        {
            return kind + ": " + f.getFullPathName() + (canWriteIn (f) ? "" : "  (admin)");
        };
        const auto shared = systemPluginFolder (format), user = userPluginFolder (format), current = folderFor (format);

        box.clear (dontSendNotification);
        box.addItem (text ("Shared", shared), sharedId);
        box.addItem (text ("My folder", user), userId);
        if (current != shared && current != user)
            box.addItem (text ("Custom", current), customId);
        box.addItem ("Browse...", browseId);
        box.setSelectedId (current == shared ? sharedId : current == user ? userId : customId, dontSendNotification);
        box.setTooltip (current.getFullPathName());
    }

    void folderChosen (ComboBox& box)
    {
        const auto format = box.getComponentID();
        const int id = box.getSelectedId();
        if (id == sharedId)    setFolder (format, systemPluginFolder (format));
        else if (id == userId) setFolder (format, userPluginFolder (format));
        else if (id == browseId)
        {
            chooser = std::make_unique<FileChooser> ("Folder for " + formatLabel (format), folderFor (format));
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                [safe = SafePointer<MainView> (this), format] (const FileChooser& fc)
                {
                    if (safe != nullptr) // cancelled: keep the folder, but reset the box
                        safe->setFolder (format, fc.getResult() != File() ? fc.getResult() : safe->folderFor (format));
                });
        }
    }

    void setFolder (const String& format, const File& folder)
    {
        if (folder == systemPluginFolder (format)) folders.erase (format);
        else                                       folders[format] = folder;

        auto* o = new DynamicObject();
        for (auto& f : folders) o->setProperty (f.first, f.second.getFullPathName());
        settings.getParentDirectory().createDirectory();
        settings.replaceWithText (JSON::toString (var (o)));

        for (auto* box : folderBoxes)
            if (box->getComponentID() == format)
                fillFolderBox (*box);
        update();
    }

    std::vector<Target> checkedTargets() const
    {
        std::vector<Target> result;
        for (auto* f : formatToggles)
            for (auto* p : pluginToggles)
                if (f->getToggleState() && p->getToggleState())
                {
                    const auto format = f->getComponentID(), plugin = p->getComponentID();
                    const auto* item = manifest.find (product().id, plugin, format);
                    result.push_back ({ plugin, format, folderFor (format).getChildFile (itemFileName (plugin, format, currentOs())),
                                        item != nullptr ? item->path : File() });
                }
        return result;
    }

    void update()
    {
        if (job != nullptr) return; // the install thread owns the manifest

        const auto& release = releaseList[(size_t) selected];
        title.setText (product().name, dontSendNotification);
        info.setText (release.version.isNotEmpty() ? "Latest release: " + release.version
                      : errors[(size_t) selected].isNotEmpty() ? errors[(size_t) selected] : "Checking GitHub...",
                      dontSendNotification);

        for (int i = 0; i < pluginToggles.size(); ++i)
        {
            const auto name = product().plugins[i];
            StringArray have;
            for (auto& f : product().formats (currentOs()))
                if (const auto* item = manifest.find (product().id, name, f))
                    if (item->path.exists())
                        have.add (formatLabel (f) + " " + item->version);
            pluginToggles[i]->setButtonText (have.isEmpty() ? name : name + "   [installed: " + have.joinIntoString (", ") + "]");
        }

        for (auto* box : folderBoxes)
            for (auto* f : formatToggles)
                if (f->getComponentID() == box->getComponentID())
                    box->setEnabled (f->getToggleState());

        const auto targets = checkedTargets();
        bool anyInstalled = false;
        for (auto& t : targets)
            anyInstalled = anyInstalled || manifest.find (product().id, t.plugin, t.format) != nullptr;

        const bool idle = job == nullptr && manifest.isReadable();
        installButton.setEnabled (idle && ! targets.empty() && release.version.isNotEmpty());
        removeButton.setEnabled (idle && anyInstalled);
        installButton.setButtonText (anyInstalled ? "Update" : "Install");
    }

    void check()
    {
        if (checker.isThreadRunning()) return;
        for (auto& r : releaseList) r = {};
        for (auto& e : errors) e = {};
        list.repaint();
        update();
        checker.startThread();
    }

    void ask (const String& heading, const String& message, const String& yes, std::function<void()> then,
              const String& no = "Cancel")
    {
        AlertWindow::showAsync (MessageBoxOptions().withTitle (heading).withMessage (message)
                                    .withButton (yes).withButton (no).withAssociatedComponent (this),
                                [then] (int result) { if (result == 1) then(); });
    }

    void confirmInstall()
    {
        const auto targets = checkedTargets();
        StringArray foreign; // at the destination but not installed by us
        StringArray others;  // another copy a DAW would also find
        int moving = 0;
        for (auto& t : targets)
        {
            if (t.old != File() && t.old != t.path && t.old.exists())
                ++moving;
            else if (t.old == File() && t.path.exists())
                foreign.add (t.path.getFileName());

            for (auto& folder : { systemPluginFolder (t.format), userPluginFolder (t.format) })
            {
                const auto other = folder.getChildFile (t.path.getFileName());
                if (other != t.path && other != t.old && other.exists())
                    others.add (other.getFullPathName());
            }
        }

        String message;
        if (moving > 0)
            message << moving << " installed item(s) will move to the selected folder.\n\n";
        if (! foreign.isEmpty())
            message << foreign.size() << " item(s) will be replaced that VialLauncher did not install, for example "
                    << foreign[0] << ".\n\n";
        if (! others.isEmpty())
            message << "Other copies exist, so your DAW may list plugins twice, for example:\n" << others[0];

        if (message.isEmpty()) { start (targets, false); return; }
        ask ("Before installing", message.trim(), "Install", [this, targets] { start (targets, false); });
    }

    void offerUpdate (const String& version)
    {
        const auto text = "VialLauncher " + version + " is available. You have " JUCE_APPLICATION_VERSION_STRING ".";
        if (job == nullptr) status.setText (text, dontSendNotification);
        ask ("Update available", text + "\n\nOpen the download page?", "Download",
             [] { URL (launcherDownloadPage).launchInDefaultBrowser(); }, "Later");
    }

    void start (std::vector<Target> targets, bool removing)
    {
        if (job != nullptr) return;
        job = std::make_unique<InstallJob> (product(), releaseList[(size_t) selected], targets, removing, manifest);
        SafePointer<MainView> safe (this);
        job->onProgress = [safe] (String text, double value)
        {
            if (safe == nullptr) return;
            safe->status.setText (text, dontSendNotification);
            safe->progress = value;
        };
        job->onDone = [safe, removing] (Result result)
        {
            if (safe == nullptr) return;
            safe->job.reset();
            safe->setBusy (false);
            safe->status.setText (result.failed() ? result.getErrorMessage() : removing ? String ("Removed.") : String ("Done. Rescan plugins in your DAW."), dontSendNotification);
            safe->update();
        };
        progress = -1.0;
        setBusy (true);
        job->startThread();
    }

    void setBusy (bool busy)
    {
        progressBar.setVisible (busy);
        for (auto* c : { (Component*) &list, (Component*) &selectAll, (Component*) &selectNone, (Component*) &refresh,
                         (Component*) &installButton, (Component*) &removeButton })
            c->setEnabled (! busy);
        for (auto* t : formatToggles) t->setEnabled (! busy);
        for (auto* t : pluginToggles) t->setEnabled (! busy);
        for (auto* b : folderBoxes) b->setEnabled (! busy);
    }

    void confirmRemove()
    {
        const auto targets = checkedTargets();
        if (! prefs.confirmUninstall) { start (targets, true); return; }
        ask ("Uninstall", "Remove the ticked plugins that VialLauncher installed? Presets and skins are kept.", "Remove",
             [this, targets] { start (targets, true); });
    }

    classic::Look& look;
    Prefs prefs;
    std::unique_ptr<PropertiesFile> preferenceFile;
    MenuBarComponent menu;
    std::unique_ptr<preferences::Window> preferencesWindow;
    Manifest manifest;
    File settings;
    std::map<String, File> folders;
    std::vector<Release> releaseList;
    std::vector<String> errors;
    int selected = 0;
    double progress = 0.0;

    ListBox list;
    Label title, info, formatsLabel, pluginsLabel, status;
    OwnedArray<Label> folderLabels;
    OwnedArray<ComboBox> folderBoxes;
    TooltipWindow tooltips { this };
    OwnedArray<ToggleButton> formatToggles, pluginToggles;
    Component pluginPanel;
    Viewport pluginView;
    TextButton selectAll { "Select all" }, selectNone { "Select none" },  refresh { "Refresh" }, installButton { "Install" }, removeButton { "Uninstall" };
    ProgressBar progressBar { progress };
    std::unique_ptr<FileChooser> chooser;
    std::unique_ptr<InstallJob> job;
    CheckJob checker;
    SelfUpdateJob selfUpdate;
};

//==============================================================================
class Window : public DocumentWindow
{
public:
    Window (File releases, classic::Look& look)
        : DocumentWindow ("VialLauncher " JUCE_APPLICATION_VERSION_STRING, classic::pal().face, DocumentWindow::minimiseButton | DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (22);
        setTitleBarTextCentred (false);
        setContentOwned (new MainView (releases, look), true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    void lookAndFeelChanged() override
    {
        DocumentWindow::lookAndFeelChanged();
        setBackgroundColour (classic::pal().face);
    }
    // With no control focused, keys arrive here.
    bool keyPressed (const KeyPress& key) override
    {
        auto* view = getContentComponent();
        return (view != nullptr && view->keyPressed (key)) || DocumentWindow::keyPressed (key);
    }
    BorderSize<int> getBorderThickness() override { return BorderSize<int> (3); }
    void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    bool isChangingFiles() const
    {
        auto* view = dynamic_cast<MainView*> (getContentComponent());
        return view != nullptr && view->isChangingFiles();
    }
};

class App : public JUCEApplication
{
public:
    const String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override    { return false; }

    void systemRequestedQuit() override
    {
        if (window == nullptr || ! window->isChangingFiles()) quit();
    }

    void initialise (const String&) override
    {
        const auto args = getCommandLineParameterArray();
        const int i = args.indexOf ("--releases");
        File releases;
        if (i >= 0 && i + 1 < args.size())
            releases = File::getCurrentWorkingDirectory().getChildFile (args[i + 1].unquoted());

        LookAndFeel::setDefaultLookAndFeel (&look);
        window = std::make_unique<Window> (releases, look);
    }
    void shutdown() override
    {
        window.reset();
        LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

private:
    classic::Look look;
    std::unique_ptr<Window> window;
};

JUCE_CREATE_APPLICATION_DEFINE (App)

// Started with "--apply <plan>" (with administrator rights) it only changes files and never opens a window.
extern "C" JUCE_MAIN_FUNCTION
{
    File plan;
   #if JUCE_WINDOWS
    const auto path = planFromCommandLine();
    if (! path.empty()) plan = File (String (path.c_str()));
   #else
    if (argc == 3 && String (argv[1]) == "--apply") plan = File (String (CharPointer_UTF8 (argv[2])));
    if (plan != File()) umask (022); // everyone must be able to read what is installed for all users
   #endif

    if (plan != File())
    {
        const int done = runPlan (plan);
        std::cout << doneMarker << done << std::endl;
        return helperExitBase + done;
    }

    JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return JUCEApplicationBase::main (JUCE_MAIN_FUNCTION_ARGS);
}
