#include "Core.h"
#include "Preferences.h"
#include "LibraryViews.h"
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
// What to do for one product: the release to take it from (unused when removing) and the items.
struct Batch { Product product; Release release; std::vector<Target> targets; };

static const char* const doneMarker = "viallauncher-done:";

// Runs the operations with administrator rights, after the system's own prompt.
// Returns how many succeeded, or -1 if permission was not given.
static int applyAsAdmin (const std::vector<FileOp>& ops, const File& temp, String& problem)
{
    const auto plan = temp.getChildFile ("plan.json");
    const auto resultFile = plan.withFileExtension ("result"); // the helper says there what it did and why it stopped
    if (! writePlan (plan, ops)) return -1;
    auto exe = File::getSpecialLocation (File::currentExecutableFile).getFullPathName();

   #if JUCE_WINDOWS
    unsigned long error = 0;
    const auto code = runWithUac (exe.toWideCharPointer(), plan.getFullPathName().toWideCharPointer(), &error);
    if (code < 0 && error != 1223)   // 1223: the user pressed No
    {
        problem = "Windows could not start the administrator helper (error " + String ((int) error) + ").";
        return -1;
    }
    if (const auto lines = StringArray::fromLines (resultFile.loadFileAsString()); lines.size() > 0 && lines[0].containsOnly ("0123456789"))
    {
        problem = lines.size() > 1 ? lines[1] : String();
        return lines[0].getIntValue();
    }
    if (code >= helperExitBase) return (int) code - helperExitBase;
    if (code >= 0) problem = "The administrator helper stopped without a result (exit code " + String ((int) code) + ").";
    return -1;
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
    if (const auto lines = StringArray::fromLines (resultFile.loadFileAsString()); lines.size() > 1)
        problem = lines[1];
    return output.contains (doneMarker) ? output.fromLastOccurrenceOf (doneMarker, false, false).getIntValue() : -1;
   #endif
}

// Downloads, installs and removes on a background thread so the window stays responsive.
class InstallJob : public Thread
{
public:
    InstallJob (std::vector<Batch> b, bool removing, Manifest& m)
        : Thread ("install"), batches (std::move (b)), remove (removing), manifest (m) {}
    ~InstallJob() override { stopThread (30000); }

    std::function<void (String, double)> onProgress;
    std::function<void (Result)> onDone;
    const std::vector<Batch>& batchList() const { return batches; }
    std::atomic<bool> applying { false }; // files are being changed: do not quit now
    String note;                          // set before onDone: plugins that were left out

    void run() override
    {
        const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallauncher", "");
        const auto result = work (temp);
        applying = false;
        temp.deleteRecursively();
        MessageManager::callAsync ([done = onDone, result] { done (result); });
    }

private:
    struct Step { FileOp op; Target target; int dependsOn = -1; bool done = false; String productId, version; };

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
            for (auto& b : batches)
                for (auto& t : b.targets)
                    if (const auto* item = manifest.find (b.product.id, t.plugin, t.format))
                        steps.push_back ({ { {}, item->path, {} }, t, -1, false, b.product.id, {} });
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
        StringArray skipped;
        std::map<String, File> unpacked; // product and asset name -> folder, so shared archives download once

        for (auto& batch : batches)
            for (auto& target : batch.targets)
            {
                const auto& product = batch.product;
                const auto* asset = findAsset (batch.release, product, currentOs(), target.format);
                if (asset == nullptr)
                    return Result::fail (product.name + " " + batch.release.version + " has no " + formatLabel (target.format)
                                         + " download for this system.");

                const auto key = product.id + "/" + asset->name;
                if (unpacked.count (key) == 0)
                {
                    const auto number = String ((int) unpacked.size());
                    const auto archive = temp.getChildFile (number + "-" + File::createLegalFileName (asset->name));
                    int last = -1;
                    auto result = download (*asset, product, archive, [&] (double v)
                    {
                        const int percent = (int) (v * 100.0);
                        if (percent != last) { last = percent; report ("Downloading " + asset->name, v); }
                        return ! threadShouldExit();
                    });
                    if (result.failed()) return result;

                    report ("Unpacking " + asset->name, -1.0);
                    const auto folder = temp.getChildFile ("unpacked" + number);
                    result = extractArchive (archive, folder);
                    if (result.failed()) return result;
                    unpacked[key] = folder;
                }

                if (threadShouldExit()) return Result::fail ("Cancelled.");

                const auto name = itemFileName (target.plugin, target.format, currentOs());
                const auto source = findItem (unpacked[key], name);
                if (source == File())
                {
                    // Newer plugins are not in older bundle releases: leave them out instead of failing the lot.
                    if (product.id == "bundle")
                    {
                        skipped.addIfNotAlreadyThere (target.plugin);
                        continue;
                    }
                    return Result::fail (name + " is not in the download.");
                }

                if (product.pack)
                {
                    const auto checked = source.isDirectory() ? checkPackFolder (source, target.plugin, currentOs())
                                                              : Result::fail ("The download does not hold the pack folder.");
                    if (checked.failed()) return Result::fail (product.name + ": " + checked.getErrorMessage());
                }

                steps.push_back ({ { source, target.path, {} }, target, -1, false, product.id, batch.release.version });
                if (target.old != File() && target.old != target.path && target.old.exists())
                    steps.push_back ({ { {}, target.old, target.path }, target, (int) steps.size() - 1, false,
                                       product.id, batch.release.version });
            }

        if (steps.empty() && ! skipped.isEmpty())
            return Result::fail (skipped.joinIntoString (", ") + (skipped.size() == 1 ? " is" : " are")
                                 + " not in this release. Choose a newer version or the nightly build.");
        if (! skipped.isEmpty())
            note = "Left out, not in this release: " + skipped.joinIntoString (", ") + ". ";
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
            String problem;
            const int done = applyAsAdmin (ops, temp, problem);
            if (done < 0)
                return Result::fail (problem.isNotEmpty() ? problem
                                                          : "Administrator permission was not given. Choose a user folder to avoid it.");
            for (int i = 0; i < jmin (done, (int) index.size()); ++i)
            {
                const auto recorded = record (steps[index[(size_t) i]]);
                if (recorded.failed()) return recorded;
            }
            if (done < (int) ops.size())
                return Result::fail ("Could not change " + ops[(size_t) done].target.getFileName()
                                     + (problem.isNotEmpty() ? ": " + problem : String (". Close your DAW and try again.")));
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
            saved = manifest.put ({ step.productId, t.plugin, t.format, step.version, step.op.target });
        else if (remove)
            saved = manifest.remove (step.productId, t.plugin, t.format);
        return saved ? Result::ok() : Result::fail ("Files changed, but the install record could not be saved.");
    }

    std::vector<Batch> batches;
    bool remove;
    Manifest& manifest; // the UI does not touch it while a job runs
};

class CheckJob : public Thread
{
public:
    explicit CheckJob (File f) : Thread ("check"), localFolder (std::move (f)) {}
    ~CheckJob() override { stopThread (60000); }

    std::function<void (int, std::vector<Release>, String)> onResult;
    std::function<void (std::vector<Product>)> onPacks;   // the effect packs of the pack catalogue, before their releases

    void run() override
    {
        // Effect packs: the catalogue says which there are; every one is then looked up like a product.
        std::vector<Product> products (catalog().begin(), catalog().begin() + (long) builtInProductCount());
        std::vector<Product> packs;
        String catalogError;
        if (localFolder != File())
        {
            String ignored;
            parsePackCatalog (localFolder.getChildFile ("packs.json").loadFileAsString(), packs, ignored);
        }
        else
        {
            const auto result = fetchPackCatalog (packs);
            if (result.failed()) packs.clear();   // no catalogue (yet): the built-in products still work
        }
        products.insert (products.end(), packs.begin(), packs.end());
        MessageManager::callAsync ([f = onPacks, packs] { f (packs); });

        for (int i = 0; i < (int) products.size() && ! threadShouldExit(); ++i)
        {
            const auto& product = products[(size_t) i];
            std::vector<Release> releases;
            String error;
            if (localFolder != File())   // --releases <folder>: offline testing
            {
                parseReleases (localFolder.getChildFile (product.repo + ".json").loadFileAsString(), releases, error, product.tagPrefix);
                // <repo>.effects.json stands in for the release assets that list the plugins of the stable and nightly builds.
                bool stable = false;
                for (auto& r : releases)
                    if (r.nightly || ! std::exchange (stable, true))
                    {
                        if (product.pack)   // <id>.pack.json stands in for the pack.json asset
                            parsePackInfo (localFolder.getChildFile (product.plugins[0] + (r.nightly ? ".nightly" : "") + ".pack.json").loadFileAsString(), r, product);
                        else
                            r.effectsKnown = parseEffectNames (localFolder.getChildFile (product.repo + (r.nightly ? ".nightly" : "") + ".effects.json")
                                                                   .loadFileAsString(), r.effects);
                    }
            }
            else
            {
                const auto result = fetchReleases (product.repo, releases, product.tagPrefix);
                if (result.failed()) error = result.getErrorMessage();
                // The newest stable release and the nightly are the ones usually installed; older ones stay unknown.
                bool stable = false;
                for (auto& r : releases)
                    if (r.nightly || ! std::exchange (stable, true))
                    {
                        if (product.pack) fetchPackInfo (r, product);
                        else              fetchEffects (r, product);
                    }
            }
            MessageManager::callAsync ([f = onResult, i, releases, error] { f (i, releases, error); });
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
class PluginsView : public Component, private ListBoxModel
{
public:
    bool isChangingFiles() const { return job != nullptr && job->applying; }
    bool isBusy() const { return job != nullptr; }
    void refreshAll() { check(); }
    std::function<void()> onBusyChanged;
    const Prefs& preferences() const { return prefs; }

    PluginsView (File releases, classic::Look& lookToUse) : look (lookToUse), manifest (dataFolder().getChildFile ("installed.json")),
                                        settings (dataFolder().getChildFile ("folders.json")), checker (releases), selfUpdate (releases)
    {
        PropertiesFile::Options options;
        options.applicationName = "settings";
        preferenceFile = std::make_unique<PropertiesFile> (dataFolder().getChildFile ("settings.xml"), options);
        prefs.load (*preferenceFile);
        look.applyTheme (prefs.appearance.theme, prefs.appearance.darkMode, prefs.appearance.colour);

        list.setModel (this);
        list.setRowHeight (36);
        list.getViewport()->setScrollBarThickness (16);
        addAndMakeVisible (list);

        for (auto* l : { &title, &info, &versionLabel, &formatsLabel, &pluginsLabel, &status })
        {
            l->setFont (classic::font (l == &title));
            l->setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (l);
        }
        versionLabel.setText ("Version:", dontSendNotification);
        addAndMakeVisible (versionBox);
        versionBox.onChange = [this] { versionChoice = versionBox.getSelectedId(); update(); };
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

        selectAll.onClick    = [this] { tickAll (true); };
        selectNone.onClick   = [this] { tickAll (false); };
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
        checker.onPacks = [safe = SafePointer<PluginsView> (this)] (std::vector<Product> packs)
        {
            if (safe != nullptr) safe->packsArrived (packs);
        };
        checker.onResult = [safe = SafePointer<PluginsView> (this)] (int i, std::vector<Release> r, String e)
        {
            if (safe == nullptr) return;
            safe->releaseList[(size_t) i] = std::move (r);
            safe->errors[(size_t) i] = e;
            safe->list.updateContent();
            safe->list.repaint();
            if (i == safe->selected || safe->everything())
            {
                if (safe->job == nullptr) safe->fillVersionBox();
                safe->update();
            }
        };

        selfUpdate.onNewer = [safe = SafePointer<PluginsView> (this)] (String version)
        {
            if (safe != nullptr) safe->offerUpdate (version);
        };

        setSize (660, 612);
        list.selectRow (prefs.rememberProduct ? jlimit (0, (int) catalog().size(),
                                                       preferenceFile->getIntValue ("lastProduct", 0)) : 0);
        if (! manifest.isReadable())
            status.setText ("installed.json is damaged. Fix or delete it before installing.", dontSendNotification);
        check();
        if (prefs.checkUpdates)
            selfUpdate.startThread();
        sendLookAndFeelChange(); // pick up the saved theme's colours
    }

    ~PluginsView() override
    {
        preferenceFile->setValue ("lastProduct", selected);
        preferenceFile->saveIfNeeded();
    }

    void applyPreferences (const Prefs& next)
    {
        const bool themeChanged = next.appearance != prefs.appearance;
        prefs = next;
        prefs.save (*preferenceFile);
        if (themeChanged) classic::apply (look, prefs.appearance);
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
        auto row = area.removeFromTop (28);
        versionLabel.setBounds (row.removeFromLeft (70));
        versionBox.setBounds (row.removeFromLeft (300).reduced (0, 2));
        row = area.removeFromTop (24);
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
    int getNumRows() override { return (int) catalog().size() + 1; }

    void paintListBoxItem (int row, Graphics& g, int w, int h, bool isSelected) override
    {
        if (row < 0 || row >= getNumRows()) return;
        const auto& colours = classic::pal();
        g.fillAll (isSelected ? colours.selection : colours.window);
        g.setColour (isSelected ? colours.selectionText : colours.text);
        g.setFont (classic::font (true));
        g.drawText (row == (int) catalog().size() ? String ("Everything") : catalog()[(size_t) row].name,
                    6, 2, w - 8, h / 2, Justification::centredLeft);
        g.setFont (classic::font());
        String line = "All products and formats";
        if (row < (int) catalog().size())
        {
            const auto* latest = stableLatest (row);
            line = latest != nullptr ? "Latest: " + latest->version
                 : nightlyOf (row) != nullptr && catalog()[(size_t) row].pack ? "Nightly build only"
                 : errors[(size_t) row].isNotEmpty() ? "Unavailable" : "Checking...";
        }
        g.drawText (line, 6, h / 2 - 1, w - 8, h / 2, Justification::centredLeft);
    }

    void selectedRowsChanged (int row) override
    {
        if (row < 0 || job != nullptr) return;
        selected = row;
        versionChoice = latestId;

        formatToggles.clear();
        for (auto& f : shownFormats())
        {
            auto* t = formatToggles.add (new ToggleButton (formatLabel (f)));
            t->setComponentID (f);
            t->setToggleState (f == "vst3" || f == "pack", dontSendNotification); // others are opt-in
            t->onClick = [this] { update(); };
            addAndMakeVisible (t);
        }
        buildFolderBoxes();
        pluginToggles.clear();
        for (auto index : shownProducts())
            for (auto& name : catalog()[(size_t) index].plugins)
            {
                const auto& owner = catalog()[(size_t) index];
                auto* t = pluginToggles.add (new ToggleButton (owner.pack ? owner.name + " (effect pack)"
                                                               : everything() && name != owner.name ? owner.name + ": " + name : name));
                t->setComponentID (owner.id + "|" + name);
                t->setToggleState (true, dontSendNotification);
                t->onClick = [this] { update(); };
                pluginPanel.addAndMakeVisible (t);
            }
        fillVersionBox();
        resized();
        repaint(); // the sunken borders move with the number of folder rows
        update();
    }

    // The last row of the list stands for every product at once.
    bool everything() const { return selected == (int) catalog().size(); }

    // The pack catalogue was read: the effect packs join the products (they come after the built-in ones, before "Everything").
    void packsArrived (const std::vector<Product>& packs)
    {
        const bool wasEverything = everything();
        const bool changed = packs.size() + builtInProductCount() != catalog().size();
        setPackProducts (packs);
        releaseList.resize (catalog().size());
        errors.resize (catalog().size());
        if (wasEverything) selected = (int) catalog().size();
        else if (selected >= (int) catalog().size()) selected = 0;
        list.updateContent();
        list.selectRow (selected, false, true);
        list.repaint();
        if (job == nullptr && changed) selectedRowsChanged (selected);
    }

    std::vector<int> shownProducts() const
    {
        std::vector<int> result;
        if (everything()) for (int i = 0; i < (int) catalog().size(); ++i) result.push_back (i);
        else              result.push_back (selected);
        return result;
    }

    StringArray shownFormats() const
    {
        StringArray all;
        for (auto i : shownProducts())
            all.addArray (catalog()[(size_t) i].formats (currentOs()));
        StringArray result;
        for (auto& f : StringArray { "vst3", "clap", "component", "lv2", "standalone", "pack" })
            if (all.contains (f)) result.add (f);
        return result;
    }

    const Release* stableLatest (int p) const
    {
        for (auto& r : releaseList[(size_t) p]) if (! r.nightly) return &r;
        return nullptr;
    }

    const Release* nightlyOf (int p) const
    {
        for (auto& r : releaseList[(size_t) p]) if (r.nightly) return &r;
        return nullptr;
    }

    enum { latestId = 1, nightlyId = 2, olderId = 10 }; // older releases: olderId + position in the list

    // The release to use for a product. In "Everything" a product with no nightly falls back to its latest stable one.
    const Release* releaseFor (int p, int choice, bool* fellBack = nullptr) const
    {
        if (choice >= olderId)
        {
            const auto index = (size_t) (choice - olderId);
            return index < releaseList[(size_t) p].size() ? &releaseList[(size_t) p][index] : nullptr;
        }
        if (choice == nightlyId)
        {
            if (auto* n = nightlyOf (p)) return n;
            if (fellBack != nullptr) *fellBack = true;
        }
        // A pack that has only been released as a nightly so far uses that, as "latest".
        if (auto* stable = stableLatest (p)) return stable;
        return catalog()[(size_t) p].pack ? nightlyOf (p) : nullptr;
    }

    // False when the chosen release lists its plugins and this one is not among them.
    bool inChosenRelease (const String& productId, const String& plugin) const
    {
        for (size_t p = 0; p < catalog().size(); ++p)
            if (catalog()[p].id == productId)
            {
                const auto* r = releaseFor ((int) p, versionChoice);
                if (r == nullptr || ! r->effectsKnown) return true;
                return std::find (r->effects.begin(), r->effects.end(), plugin) != r->effects.end();
            }
        return true;
    }

    static bool unavailable (const Component& c) { return (bool) c.getProperties() ["unavailable"]; }

    void fillVersionBox()
    {
        versionBox.clear (dontSendNotification);
        if (everything())
        {
            versionBox.addItem ("Latest stable of each", latestId);
            versionBox.addItem ("Nightly builds (where available) - unstable", nightlyId);
        }
        else
        {
            const auto& versions = releaseList[(size_t) selected];
            const auto* latest = stableLatest (selected);
            if (latest == nullptr && catalog()[(size_t) selected].pack && nightlyOf (selected) != nullptr)
                versionBox.addItem ("Nightly build, " + nightlyOf (selected)->version.fromFirstOccurrenceOf ("-", false, false)
                                        + " - unstable", latestId);   // not released as stable yet
            else
                versionBox.addItem (latest != nullptr ? "Latest stable (" + latest->version + ")" : String ("Latest stable"), latestId);
            if (auto* nightly = nightlyOf (selected); nightly != nullptr && (latest != nullptr || ! catalog()[(size_t) selected].pack))
                versionBox.addItem ("Nightly build, " + nightly->version.fromFirstOccurrenceOf ("-", false, false) + " - unstable", nightlyId);
            if (latest != nullptr)
                for (size_t i = 0; i < versions.size(); ++i)
                    if (! versions[i].nightly && &versions[i] != latest)
                        versionBox.addItem (versions[i].version, olderId + (int) i);
        }
        if (versionBox.indexOfItemId (versionChoice) < 0) versionChoice = latestId;
        versionBox.setSelectedId (versionChoice, dontSendNotification);
    }

    void tickAll (bool on)
    {
        for (auto* t : formatToggles) t->setToggleState (on, dontSendNotification);
        for (auto* t : pluginToggles) t->setToggleState (on && ! unavailable (*t), dontSendNotification);
        update();
    }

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
        for (auto& format : shownFormats())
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
                [safe = SafePointer<PluginsView> (this), format] (const FileChooser& fc)
                {
                    if (safe != nullptr) // cancelled: keep the folder, but reset the box
                    {
                        auto chosenFolder = fc.getResult() != File() ? fc.getResult() : safe->folderFor (format);
                        // A pack is a folder in a folder called "effects"; hosts and the launcher both look for that name.
                        if (format == "pack" && ! chosenFolder.getFileName().equalsIgnoreCase ("effects"))
                            chosenFolder = chosenFolder.getChildFile ("Effects");
                        safe->setFolder (format, chosenFolder);
                    }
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

    // VialFX and VialSynth no longer contain Ultracomb: it is an effect pack, installed with them unless switched off in
    // the preferences. Not when the pack is already part of the request (it was ticked itself, or "Everything").
    void addDefaultPacks (std::vector<Batch>& batches, StringArray* fallbacks) const
    {
        bool hostInstalled = false, hasPack = false;
        for (auto& b : batches)
        {
            if (b.product.id == "vialfx" || b.product.id == "vialsynth") hostInstalled = true;
            if (b.product.id == "pack-ultracomb") hasPack = true;
        }
        if (! hostInstalled || hasPack) return;
        for (int index = 0; index < (int) catalog().size(); ++index)
        {
            const auto& product = catalog()[(size_t) index];
            if (product.id != "pack-ultracomb") continue;
            Batch batch { product, {}, {} };
            bool fellBack = false;
            if (auto* r = releaseFor (index, latestId, &fellBack)) batch.release = *r; else return;
            if (packBlocker (batch.release, manifest).isNotEmpty()) return;
            const auto* item = manifest.find (product.id, product.plugins[0], "pack");
            batch.targets.push_back ({ product.plugins[0], "pack", folderFor ("pack").getChildFile (itemFileName (product.plugins[0], "pack", currentOs())),
                                       item != nullptr ? item->path : File() });
            batches.push_back (std::move (batch));
            return;
        }
    }

    // What the ticked boxes ask for, by product. Releases are filled in only when installing.
    std::vector<Batch> checkedBatches (bool installing, StringArray* fallbacks = nullptr) const
    {
        std::vector<Batch> result;
        for (auto index : shownProducts())
        {
            const auto& product = catalog()[(size_t) index];
            Batch batch { product, {}, {} };
            if (installing)
            {
                bool fellBack = false;
                if (auto* r = releaseFor (index, versionChoice, &fellBack)) batch.release = *r;
                if (fellBack && fallbacks != nullptr) fallbacks->add (product.name);
                if (product.pack && packBlocker (batch.release, manifest).isNotEmpty()) continue;   // the host is too old
            }
            for (auto* f : formatToggles)
                for (auto* pl : pluginToggles)
                {
                    const auto format = f->getComponentID();
                    const auto id = pl->getComponentID();
                    if (! f->getToggleState() || ! pl->getToggleState() || unavailable (*pl) || ! id.startsWith (product.id + "|")
                          || ! product.formats (currentOs()).contains (format))
                        continue;
                    const auto plugin = id.fromFirstOccurrenceOf ("|", false, false);
                    const auto* item = manifest.find (product.id, plugin, format);
                    batch.targets.push_back ({ plugin, format, folderFor (format).getChildFile (itemFileName (plugin, format, currentOs())),
                                               item != nullptr ? item->path : File() });
                }
            if (! batch.targets.empty()) result.push_back (std::move (batch));
        }
        if (installing && prefs.installDefaultPacks) addDefaultPacks (result, fallbacks);
        return result;
    }

    void update()
    {
        if (job != nullptr) return; // the install thread owns the manifest

        title.setText (everything() ? String ("Everything") : catalog()[(size_t) selected].name, dontSendNotification);
        if (everything())
            info.setText ("Installs the ticked formats of every plugin below.", dontSendNotification);
        else if (const auto* chosen = releaseFor (selected, versionChoice);
                 chosen != nullptr && catalog()[(size_t) selected].pack && packBlocker (*chosen, manifest).isNotEmpty())
            info.setText (packBlocker (*chosen, manifest), dontSendNotification);
        else if (const auto* chosen = releaseFor (selected, versionChoice))
            info.setText (chosen->nightly ? "Nightly build from " + chosen->version.fromFirstOccurrenceOf ("-", false, false)
                                                + " (unsigned test build)"
                                          : "Release " + chosen->version, dontSendNotification);
        else
            info.setText (errors[(size_t) selected].isNotEmpty() ? errors[(size_t) selected] : "Checking GitHub...", dontSendNotification);

        for (auto* t : pluginToggles)
        {
            const auto id = t->getComponentID();
            const auto productId = id.upToFirstOccurrenceOf ("|", false, false);
            const auto name = id.fromFirstOccurrenceOf ("|", false, false);
            StringArray have;
            for (auto& f : StringArray { "vst3", "clap", "component", "lv2", "standalone", "pack" })
                if (const auto* item = manifest.find (productId, name, f))
                    if (item->path.exists())
                        have.add (formatLabel (f) + " " + item->version);
            auto label = t->getButtonText().upToFirstOccurrenceOf ("   [", false, false);   // (the text before the status)
            const bool missing = ! inChosenRelease (productId, name), wasMissing = unavailable (*t);
            t->getProperties().set ("unavailable", missing);
            if (missing || wasMissing) t->setToggleState (! missing, dontSendNotification); // ticked again once it is available
            t->setEnabled (job == nullptr && ! missing);
            t->setButtonText (missing ? label + "   [not in this version]"
                                      : have.isEmpty() ? label : label + "   [installed: " + have.joinIntoString (", ") + "]");
        }

        for (auto* box : folderBoxes)
            for (auto* f : formatToggles)
                if (f->getComponentID() == box->getComponentID())
                    box->setEnabled (f->getToggleState());

        const auto batches = checkedBatches (true);
        bool anyInstalled = false, ready = ! batches.empty(), newer = false, older = false;
        for (auto& b : batches)
        {
            ready = ready && b.release.version.isNotEmpty();
            for (auto& t : b.targets)
                if (const auto* item = manifest.find (b.product.id, t.plugin, t.format))
                {
                    anyInstalled = true;
                    if (item->version == b.release.version || b.release.nightly || item->version.startsWith ("nightly")) continue;
                    (isNewerVersion (b.release.version, item->version) ? newer : older) = true;
                }
        }

        const bool idle = job == nullptr && manifest.isReadable();
        versionBox.setEnabled (idle);
        installButton.setEnabled (idle && ready);
        removeButton.setEnabled (idle && anyInstalled);
        installButton.setButtonText (! anyInstalled ? "Install" : newer && ! older ? "Update" : older && ! newer ? "Downgrade" : "Reinstall");
    }

    void check()
    {
        if (checker.isThreadRunning()) return;
        for (auto& r : releaseList) r.clear();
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
        StringArray fallbacks;
        const auto batches = checkedBatches (true, &fallbacks);
        StringArray foreign; // at the destination but not installed by us
        StringArray others;  // another copy a DAW would also find
        int moving = 0, changing = 0, downgrading = 0;
        bool nightly = false;
        for (auto& b : batches)
        {
            nightly = nightly || b.release.nightly;
            for (auto& t : b.targets)
            {
                if (t.old != File() && t.old != t.path && t.old.exists())
                    ++moving;
                else if (t.old == File() && t.path.exists())
                    foreign.add (t.path.getFileName());

                if (const auto* item = manifest.find (b.product.id, t.plugin, t.format))
                    if (item->version != b.release.version)
                    {
                        ++changing;
                        if (! b.release.nightly && ! item->version.startsWith ("nightly")
                              && isNewerVersion (item->version, b.release.version))
                            ++downgrading;
                    }

                for (auto& folder : { systemPluginFolder (t.format), userPluginFolder (t.format) })
                {
                    const auto other = folder.getChildFile (t.path.getFileName());
                    if (other != t.path && other != t.old && other.exists())
                        others.add (other.getFullPathName());
                }
            }
        }

        String message;
        if (nightly)
            message << "Nightly builds are unsigned test builds and may be unstable. Saved projects may not open in the stable version afterwards.\n\n";
        if (! fallbacks.isEmpty())
            message << "No nightly build exists for " << fallbacks.joinIntoString (", ") << "; its latest stable release is used.\n\n";
        if (downgrading > 0)
            message << downgrading << " item(s) will be replaced by an older version.\n\n";
        else if (changing > 0 && nightly)
            message << changing << " installed item(s) will change version.\n\n";
        if (moving > 0)
            message << moving << " installed item(s) will move to the selected folder.\n\n";
        if (! foreign.isEmpty())
            message << foreign.size() << " item(s) will be replaced that VialLauncher did not install, for example "
                    << foreign[0] << ".\n\n";
        if (! others.isEmpty())
            message << "Other copies exist, so your DAW may list plugins twice, for example:\n" << others[0];

        if (message.isEmpty()) { start (batches, false); return; }
        ask ("Before installing", message.trim(), "Install", [this, batches] { start (batches, false); });
    }

    void offerUpdate (const String& version)
    {
        const auto text = "VialLauncher " + version + " is available. You have " JUCE_APPLICATION_VERSION_STRING ".";
        if (job == nullptr) status.setText (text, dontSendNotification);
        ask ("Update available", text + "\n\nOpen the download page?", "Download",
             [] { URL (launcherDownloadPage).launchInDefaultBrowser(); }, "Later");
    }

    void start (std::vector<Batch> batches, bool removing)
    {
        if (job != nullptr) return;
        job = std::make_unique<InstallJob> (std::move (batches), removing, manifest);
        SafePointer<PluginsView> safe (this);
        job->onProgress = [safe] (String text, double value)
        {
            if (safe == nullptr) return;
            safe->status.setText (text, dontSendNotification);
            safe->progress = value;
        };
        bool packsOnly = true;
        for (auto& b : job->batchList()) packsOnly = packsOnly && b.product.pack;
        job->onDone = [safe, removing, packsOnly] (Result result)
        {
            if (safe == nullptr) return;
            const auto note = safe->job != nullptr ? safe->job->note : String();
            safe->job.reset();
            safe->setBusy (false);
            safe->status.setText (result.failed() ? result.getErrorMessage()
                                                  : removing ? String ("Removed.")
                                                  : note + (packsOnly ? "Done. Restart your DAW: plugins look for effect packs when they start."
                                                                      : "Done. Rescan plugins in your DAW."), dontSendNotification);
            safe->update();
        };
        progress = -1.0;
        setBusy (true);
        job->startThread();
    }

    void setBusy (bool busy)
    {
        progressBar.setVisible (busy);
        if (onBusyChanged) onBusyChanged();
        for (auto* c : { (Component*) &list, (Component*) &selectAll, (Component*) &selectNone, (Component*) &refresh,
                         (Component*) &installButton, (Component*) &removeButton })
            c->setEnabled (! busy);
        versionBox.setEnabled (! busy);
        for (auto* t : formatToggles) t->setEnabled (! busy);
        for (auto* t : pluginToggles) t->setEnabled (! busy && ! unavailable (*t));
        for (auto* b : folderBoxes) b->setEnabled (! busy);
    }

    void confirmRemove()
    {
        const auto batches = checkedBatches (false);
        if (! prefs.confirmUninstall) { start (batches, true); return; }
        ask ("Uninstall", "Remove the ticked plugins that VialLauncher installed? Presets and skins are kept.", "Remove",
             [this, batches] { start (batches, true); });
    }

    classic::Look& look;
    Prefs prefs;
    std::unique_ptr<PropertiesFile> preferenceFile;
    Manifest manifest;
    File settings;
    std::map<String, File> folders;
    std::vector<std::vector<Release>> releaseList;
    int versionChoice = latestId;
    std::vector<String> errors;
    int selected = 0;
    double progress = 0.0;

    ListBox list;
    Label title, info, versionLabel, formatsLabel, pluginsLabel, status;
    ComboBox versionBox;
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
class MainView : public Component, private MenuBarModel
{
public:
    MainView (File releases, File presetCatalog, classic::Look& lookToUse)
        : look (lookToUse), plugins (releases, lookToUse),
          library (dataFolders(), dataFolder().getChildFile ("library.json")),
          jobs (library), presets (library, jobs), catalogTab (library, jobs, presetCatalog),
          preferencesTab (plugins.preferences(), { [this] (const Prefs& p) { plugins.applyPreferences (p); menuItemsChanged(); } })
    {
        menu.setModel (this);
        addAndMakeVisible (menu);
        setWantsKeyboardFocus (true);

        const auto face = classic::pal().face;
        tabs.addTab ("Plugins", face, &plugins, false);
        tabs.addTab ("Presets", face, &presets, false);
        tabs.addTab ("Catalog", face, &catalogTab, false);
        tabs.addTab ("Preferences", face, &preferencesTab, false);
        tabs.setTabBarDepth (26);
        tabs.setOutline (0);
        addAndMakeVisible (tabs);

        jobs.onStateChanged = [this] { presets.updateEnabled(); catalogTab.updateEnabled(); };
        catalogTab.onInstalled = [this] { presets.refresh(); };

        setSize (720, 660);
        presets.refresh();
        catalogTab.load();
        sendLookAndFeelChange();
    }

    ~MainView() override { menu.setModel (nullptr); }

    bool isChangingFiles() const { return plugins.isChangingFiles() || jobs.busy(); }

    bool keyPressed (const KeyPress& key) override
    {
        if (key != KeyPress (',', ModifierKeys::commandModifier, 0)) return false;
        tabs.setCurrentTabIndex (3);
        return true;
    }

    void lookAndFeelChanged() override
    {
        for (int i = 0; i < tabs.getNumTabs(); ++i) tabs.setTabBackgroundColour (i, classic::pal().face);
        repaint();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (classic::pal().face);
        g.setColour (classic::pal().shadow);
        g.fillRect (0, menu.getBottom(), getWidth(), 1);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        menu.setBounds (bounds.removeFromTop (21));
        bounds.removeFromTop (5);
        tabs.setBounds (bounds.reduced (2, 0));
    }

private:
    enum { refreshCmd = 1, quitCmd, darkCmd, prefsCmd, aboutCmd, themeCmd = 100, colourCmd = 200 };

    StringArray getMenuBarNames() override { return { "File", "Options", "Help" }; }

    PopupMenu getMenuForIndex (int index, const String&) override
    {
        PopupMenu m;
        if (index == 0)
        {
            m.addItem (refreshCmd, "Refresh", ! plugins.isBusy() && ! jobs.busy());
            m.addSeparator();
            m.addItem (quitCmd, "Exit");
        }
        else if (index == 1)
        {
            auto appearance = plugins.preferences().appearance;
            classic::addMenuItems (m, appearance, darkCmd, themeCmd, colourCmd);
            m.addItem (prefsCmd, "Preferences...   Ctrl+,");
        }
        else m.addItem (aboutCmd, "About...");
        return m;
    }

    void menuItemSelected (int command, int) override
    {
        auto next = plugins.preferences();
        if (command == refreshCmd) { plugins.refreshAll(); presets.refresh(); catalogTab.load(); }
        else if (command == quitCmd) JUCEApplication::getInstance()->systemRequestedQuit();
        else if (command == prefsCmd) tabs.setCurrentTabIndex (3);
        else if (command == aboutCmd)
            AlertWindow::showAsync (MessageBoxOptions().withTitle ("About")
                                        .withMessage ("VialLauncher " JUCE_APPLICATION_VERSION_STRING
                                                      "\n\nInstalls and updates VialSynth, VialFX, VialFX-Bundle and their presets.\nGPLv3.")
                                        .withButton ("OK").withAssociatedComponent (this), nullptr);
        else if (classic::handleMenuCommand (command, next.appearance, darkCmd, themeCmd, colourCmd))
            plugins.applyPreferences (next);
    }

    classic::Look& look;
    PluginsView plugins;
    Library library;
    libraryui::Jobs jobs;
    libraryui::PresetsTab presets;
    libraryui::CatalogTab catalogTab;
    preferences::Content preferencesTab;
    MenuBarComponent menu;
    TabbedComponent tabs { TabbedButtonBar::TabsAtTop };
};

//==============================================================================
class Window : public DocumentWindow
{
public:
    Window (File releases, File presetCatalog, classic::Look& look)
        : DocumentWindow ("VialLauncher " JUCE_APPLICATION_VERSION_STRING, classic::pal().face, DocumentWindow::minimiseButton | DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (22);
        setTitleBarTextCentred (false);
        setContentOwned (new MainView (releases, presetCatalog, look), true);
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
        const int c = args.indexOf ("--preset-catalog");   // a local presets.json, for trying a catalog out
        File presetCatalog;
        if (c >= 0 && c + 1 < args.size())
            presetCatalog = File::getCurrentWorkingDirectory().getChildFile (args[c + 1].unquoted());

        LookAndFeel::setDefaultLookAndFeel (&look);
        window = std::make_unique<Window> (releases, presetCatalog, look);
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
        String why;
        const int done = runPlan (plan, &why);
        plan.withFileExtension ("result").replaceWithText (String (done) + "\n" + why.replace ("\n", " "));
        std::cout << doneMarker << done << std::endl;
        return helperExitBase + done;
    }

    JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return JUCEApplicationBase::main (JUCE_MAIN_FUNCTION_ARGS);
}
