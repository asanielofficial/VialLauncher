#include "Core.h"
#include "ClassicLookAndFeel.h"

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

struct Target { String plugin, format; File path; };

// Downloads and installs on a background thread so the window stays responsive.
class InstallJob : public Thread
{
public:
    InstallJob (Product p, Release r, std::vector<Target> t, Manifest& m)
        : Thread ("install"), product (std::move (p)), release (std::move (r)), targets (std::move (t)), manifest (m) {}
    ~InstallJob() override { stopThread (30000); }

    std::function<void (String, double)> onProgress;
    std::function<void (Result)> onDone;

    void run() override
    {
        const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallauncher", "");
        const auto result = install (temp);
        temp.deleteRecursively();
        MessageManager::callAsync ([done = onDone, result] { done (result); });
    }

private:
    void report (const String& text, double value)
    {
        MessageManager::callAsync ([f = onProgress, text, value] { f (text, value); });
    }

    Result install (const File& temp)
    {
        if (temp.createDirectory().failed()) return Result::fail ("Cannot create a temporary folder.");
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
            report ("Installing " + target.plugin + " (" + formatLabel (target.format) + ")", -1.0);

            const auto source = findPlugin (unpacked[asset->name], target.plugin, target.format);
            if (source == File()) return Result::fail (target.plugin + "." + target.format + " is not in the download.");

            const auto result = replaceItem (source, target.path);
            if (result.failed()) return result;
            if (! manifest.put ({ product.id, target.plugin, target.format, release.version, target.path }))
                return Result::fail ("Installed, but the install record could not be saved.");
        }
        return Result::ok();
    }

    Product product;
    Release release;
    std::vector<Target> targets;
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
                const auto result = fetchLatestRelease (product, release);
                if (result.failed()) error = result.getErrorMessage();
            }
            MessageManager::callAsync ([f = onResult, i, release, error] { f (i, release, error); });
        }
    }
    File localFolder;
};

//==============================================================================
class MainView : public Component, private ListBoxModel
{
public:
    explicit MainView (File releases) : manifest (dataFolder().getChildFile ("installed.json")),
                                        settings (dataFolder().getChildFile ("folders.json")), checker (releases)
    {
        list.setModel (this);
        list.setRowHeight (36);
        list.getViewport()->setScrollBarThickness (16);
        addAndMakeVisible (list);

        for (auto* l : { &title, &info, &formatsLabel, &pluginsLabel, &folderLabel, &status })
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

        for (auto* b : { &selectAll, &selectNone, &changeFolder, &refresh, &installButton, &removeButton })
            addAndMakeVisible (b);
        addAndMakeVisible (progressBar);
        progressBar.setPercentageDisplay (false);
        progressBar.setVisible (false);

        selectAll.onClick    = [this] { for (auto* t : pluginToggles) t->setToggleState (true, dontSendNotification); update(); };
        selectNone.onClick   = [this] { for (auto* t : pluginToggles) t->setToggleState (false, dontSendNotification); update(); };
        changeFolder.onClick = [this] { chooseFolder(); };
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

        setSize (660, 460);
        list.selectRow (0);
        if (! manifest.isReadable())
            status.setText ("installed.json is damaged. Fix or delete it before installing.", dontSendNotification);
        check();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (classic::face);
        for (auto* c : { (Component*) &list, (Component*) &pluginView })
        {
            g.setColour (classic::light);
            g.fillRect (c->getBounds().expanded (2));
            classic::bevel (g, c->getBounds().expanded (2), true);
        }
        classic::bevel (g, status.getBounds(), true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8);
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
        for (auto* t : formatToggles) t->setBounds (row.removeFromLeft (75));
        row = area.removeFromTop (26);
        pluginsLabel.setBounds (row.removeFromLeft (70));
        selectNone.setBounds (row.removeFromRight (90).reduced (0, 2));
        row.removeFromRight (6);
        selectAll.setBounds (row.removeFromRight (90).reduced (0, 2));

        auto folderRow = area.removeFromBottom (25);
        changeFolder.setBounds (folderRow.removeFromRight (90));
        folderLabel.setBounds (folderRow);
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
        g.fillAll (isSelected ? classic::navy : classic::light);
        g.setColour (isSelected ? classic::light : classic::dark);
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
            t->setToggleState (f == "vst3", dontSendNotification);
            t->onClick = [this] { update(); };
            addAndMakeVisible (t);
        }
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
        update();
    }

    const Product& product() const { return catalog()[(size_t) selected]; }

    File folderFor (const String& format) const
    {
        const auto found = folders.find (format);
        return found != folders.end() ? found->second : defaultPluginFolder (format);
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
                    // Updates go where the plugin already is.
                    result.push_back ({ plugin, format, item != nullptr ? item->path
                                        : folderFor (format).getChildFile (plugin + "." + format) });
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

        StringArray paths;
        for (auto* f : formatToggles)
            if (f->getToggleState())
                paths.add (folderFor (f->getComponentID()).getFullPathName());
        folderLabel.setText ("Install to: " + paths.joinIntoString ("; "), dontSendNotification);
        folderLabel.setTooltip (paths.joinIntoString ("\n"));

        const auto targets = checkedTargets();
        bool anyInstalled = false;
        for (auto& t : targets)
            anyInstalled = anyInstalled || manifest.find (product().id, t.plugin, t.format) != nullptr;

        const bool idle = job == nullptr && manifest.isReadable();
        installButton.setEnabled (idle && ! targets.empty() && release.version.isNotEmpty());
        removeButton.setEnabled (idle && anyInstalled);
        installButton.setButtonText (anyInstalled ? "Update" : "Install");
        changeFolder.setEnabled (idle && ! paths.isEmpty());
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

    void chooseFolder()
    {
        // One format at a time: the first one ticked.
        String format;
        for (auto* f : formatToggles)
            if (f->getToggleState()) { format = f->getComponentID(); break; }

        chooser = std::make_unique<FileChooser> ("Folder for " + formatLabel (format) + " plugins", folderFor (format));
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
            [this, format] (const FileChooser& fc)
            {
                if (fc.getResult() == File()) return;
                folders[format] = fc.getResult();
                auto* o = new DynamicObject();
                for (auto& f : folders) o->setProperty (f.first, f.second.getFullPathName());
                settings.getParentDirectory().createDirectory();
                settings.replaceWithText (JSON::toString (var (o)));
                update();
            });
    }

    void ask (const String& heading, const String& message, const String& yes, std::function<void()> then)
    {
        AlertWindow::showAsync (MessageBoxOptions().withTitle (heading).withMessage (message)
                                    .withButton (yes).withButton ("Cancel").withAssociatedComponent (this),
                                [then] (int result) { if (result == 1) then(); });
    }

    void confirmInstall()
    {
        const auto targets = checkedTargets();
        StringArray foreign; // present on disk but not installed by us
        for (auto& t : targets)
            if (manifest.find (product().id, t.plugin, t.format) == nullptr && t.path.exists())
                foreign.add (t.path.getFileName());

        if (foreign.isEmpty()) { install (targets); return; }
        ask ("Replace existing plugins?",
             String (foreign.size()) + " plugin(s) already exist and were not installed by VialLauncher, for example "
                 + foreign[0] + ".", "Replace", [this, targets] { install (targets); });
    }

    void install (std::vector<Target> targets)
    {
        job = std::make_unique<InstallJob> (product(), releaseList[(size_t) selected], targets, manifest);
        SafePointer<MainView> safe (this);
        job->onProgress = [safe] (String text, double value)
        {
            if (safe == nullptr) return;
            safe->status.setText (text, dontSendNotification);
            safe->progress = value;
        };
        job->onDone = [safe] (Result result)
        {
            if (safe == nullptr) return;
            safe->job.reset();
            safe->setBusy (false);
            safe->status.setText (result.wasOk() ? "Done. Rescan plugins in your DAW." : result.getErrorMessage(), dontSendNotification);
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
                         (Component*) &installButton, (Component*) &removeButton, (Component*) &changeFolder })
            c->setEnabled (! busy);
        for (auto* t : formatToggles) t->setEnabled (! busy);
        for (auto* t : pluginToggles) t->setEnabled (! busy);
    }

    void confirmRemove()
    {
        const auto targets = checkedTargets();
        const auto id = product().id;
        ask ("Uninstall", "Remove the ticked plugins that VialLauncher installed? Presets and skins are kept.", "Remove",
             [this, targets, id]
             {
                 String message = "Removed.";
                 for (auto& t : targets)
                 {
                     const auto result = uninstall (manifest, id, t.plugin, t.format);
                     if (result.failed()) { message = result.getErrorMessage(); break; }
                 }
                 status.setText (message, dontSendNotification);
                 update();
             });
    }

    Manifest manifest;
    File settings;
    std::map<String, File> folders;
    std::vector<Release> releaseList;
    std::vector<String> errors;
    int selected = 0;
    double progress = 0.0;

    ListBox list;
    Label title, info, formatsLabel, pluginsLabel, status;
    Label folderLabel;
    TooltipWindow tooltips { this };
    OwnedArray<ToggleButton> formatToggles, pluginToggles;
    Component pluginPanel;
    Viewport pluginView;
    TextButton selectAll { "Select all" }, selectNone { "Select none" }, changeFolder { "Change..." },
               refresh { "Refresh" }, installButton { "Install" }, removeButton { "Uninstall" };
    ProgressBar progressBar { progress };
    std::unique_ptr<FileChooser> chooser;
    std::unique_ptr<InstallJob> job;
    CheckJob checker;
};

//==============================================================================
class Window : public DocumentWindow
{
public:
    explicit Window (File releases)
        : DocumentWindow ("VialLauncher", classic::face, DocumentWindow::minimiseButton | DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (22);
        setTitleBarTextCentred (false);
        setContentOwned (new MainView (releases), true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    BorderSize<int> getBorderThickness() override { return BorderSize<int> (3); }
    void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class App : public JUCEApplication
{
public:
    const String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override    { return false; }

    void initialise (const String&) override
    {
        const auto args = getCommandLineParameterArray();
        const int i = args.indexOf ("--releases");
        File releases;
        if (i >= 0 && i + 1 < args.size())
            releases = File::getCurrentWorkingDirectory().getChildFile (args[i + 1].unquoted());

        LookAndFeel::setDefaultLookAndFeel (&look);
        window = std::make_unique<Window> (releases);
    }
    void shutdown() override
    {
        window.reset();
        LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

private:
    classic::LookAndFeel look;
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (App)
