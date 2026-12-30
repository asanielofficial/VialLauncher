// The Presets and Catalog tabs.
#pragma once
#include "Library.h"
#include "Core.h"

namespace libraryui
{
using namespace juce;
using namespace vial;

// Runs one file job at a time on its own thread; both tabs share it.
class Jobs : private Thread
{
public:
    explicit Jobs (Library& l) : Thread ("library"), library (l) {}
    ~Jobs() override { stopThread (60000); }

    bool busy() const { return working; }
    std::function<void()> onStateChanged;                 // busy or not, or the files changed

    void run (std::function<String (Library&)> work, std::function<void (String)> done)
    {
        if (working) return;
        stopThread (60000);
        working = true;
        task = std::move (work);
        finished = std::move (done);
        if (onStateChanged) onStateChanged();
        startThread();
    }

private:
    void run() override
    {
        const auto message = task (library);
        const std::weak_ptr<int> alive (token);
        MessageManager::callAsync ([this, alive, message]
        {
            if (alive.expired()) return;
            working = false;
            if (finished) finished (message);
            if (onStateChanged) onStateChanged();
        });
    }

    Library& library;
    std::atomic<bool> working { false };
    std::function<String (Library&)> task;
    std::function<void (String)> finished;
    std::shared_ptr<int> token = std::make_shared<int> (0);
};

inline void sunken (Graphics& g, Component& c)
{
    g.setColour (classic::pal().window);
    g.fillRect (c.getBounds().expanded (2));
    classic::bevel (g, c.getBounds().expanded (2), true);
}

// Asks for one line of text.
inline void askText (Component* parent, const String& title, const String& message, const String& initial,
                     std::function<void (String)> then)
{
    auto* w = new AlertWindow (title, message, MessageBoxIconType::NoIcon, parent);
    w->addTextEditor ("t", initial);
    w->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
    w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
    w->enterModalState (true, ModalCallbackFunction::create ([w, then] (int result)
    {
        if (result == 1) then (w->getTextEditorContents ("t").trim());
    }), true);
}

//==============================================================================
class PresetsTab : public Component, public FileDragAndDropTarget, private TableListBoxModel
{
public:
    PresetsTab (Library& l, Jobs& j) : library (l), jobs (j)
    {
        search.setTextToShowWhenEmpty ("Search name, author, style or pack", Colours::grey);
        search.onTextChange = [this] { filter(); };
        addAndMakeVisible (search);

        type.addItem ("All types", 1);
        for (int k = 0; k <= (int) Kind::skin; ++k) type.addItem (kindName ((Kind) k), k + 2);
        plugin.addItem ("Both plugins", 1);
        plugin.addItem ("VialSynth", 2);
        plugin.addItem ("VialFX", 3);
        for (auto* c : { &type, &plugin, &packBox })
        {
            c->setSelectedId (1, dontSendNotification);
            c->onChange = [this] { filter(); };
            addAndMakeVisible (c);
        }

        auto& header = table.getHeader();
        const int flags = TableHeaderComponent::visible | TableHeaderComponent::resizable | TableHeaderComponent::sortable;
        header.addColumn ("Name", 1, 190, 80, -1, flags);
        header.addColumn ("Type", 2, 80, 50, -1, flags);
        header.addColumn ("Pack", 3, 130, 60, -1, flags);
        header.addColumn ("Author", 4, 100, 60, -1, flags);
        header.addColumn ("Style", 5, 70, 40, -1, flags);
        header.addColumn ("Plugin", 6, 72, 50, -1, flags);
        header.setSortColumnId (1, true);
        table.setModel (this);
        table.setMultipleSelectionEnabled (true);
        table.setRowHeight (20);
        table.setHeaderHeight (20);
        addAndMakeVisible (table);

        sharedLabel.setText ("Add wavetables, samples, LFOs and skins to:", dontSendNotification);
        addAndMakeVisible (sharedLabel);
        for (auto* t : { &toSynth, &toFx })
        {
            t->setToggleState (true, dontSendNotification);
            addAndMakeVisible (t);
        }

        for (auto* b : buttons()) addAndMakeVisible (b);
        addFiles.onClick = [this] { chooseFiles(); };
        addFolder.onClick = [this] { chooseFolder(); };
        addLink.onClick = [this] { askLink(); };
        move.onClick = [this] { askMove(); };
        renameButton.onClick = [this] { askRename(); };
        deleteButton.onClick = [this] { askDelete(); };
        duplicates.onClick = [this] { findDuplicates(); };
        removePack.onClick = [this] { askRemovePack(); };
        exportButton.onClick = [this] { chooseExport(); };
        backupButton.onClick = [this] { chooseBackup(); };

        status.setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (status);
    }

    // Reads the folders again.
    void refresh (const String& message = {})
    {
        if (message.isNotEmpty()) status.setText (message, dontSendNotification);
        auto found = std::make_shared<std::vector<Entry>>();
        SafePointer<PresetsTab> safe (this);
        jobs.run ([found] (Library& l) { *found = l.scan(); return String(); },
                  [safe, found] (String)
                  {
                      if (safe == nullptr) return;
                      safe->entries = std::move (*found);
                      safe->fillPacks();
                      safe->filter();
                      if (safe->status.getText().isEmpty() && safe->entries.empty())
                          safe->status.setText ("Nothing yet. Drop presets, banks, zips or folders here.", dontSendNotification);
                  });
    }

    void updateEnabled()
    {
        const bool idle = ! jobs.busy() && library.isReadable();
        const int n = table.getNumSelectedRows();
        for (auto* b : buttons()) b->setEnabled (idle);
        move.setEnabled (idle && n > 0);
        renameButton.setEnabled (idle && n == 1);
        deleteButton.setEnabled (idle && n > 0);
        exportButton.setEnabled (idle && ! shown.empty());
        backupButton.setEnabled (idle && ! entries.empty());
        removePack.setEnabled (idle && chosenPackInstalled());
        if (! library.isReadable())
            status.setText ("library.json is damaged. Fix or delete it first.", dontSendNotification);
    }

    bool isInterestedInFileDrag (const StringArray&) override { return ! jobs.busy(); }
    void filesDropped (const StringArray& files, int, int) override
    {
        Array<File> list;
        for (auto& f : files) list.add (File (f));
        add (list);
    }

    void paint (Graphics& g) override
    {
        g.fillAll (classic::pal().face);
        sunken (g, table);
        classic::bevel (g, status.getBounds(), true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8);
        auto top = area.removeFromTop (22);
        packBox.setBounds (top.removeFromRight (140));
        top.removeFromRight (6);
        plugin.setBounds (top.removeFromRight (110));
        top.removeFromRight (6);
        type.setBounds (top.removeFromRight (100));
        top.removeFromRight (6);
        search.setBounds (top);
        area.removeFromTop (8);

        status.setBounds (area.removeFromBottom (22));
        area.removeFromBottom (6);
        auto row = area.removeFromBottom (25);
        for (auto* b : { &move, &renameButton, &deleteButton, &duplicates, &removePack })
            place (row, *b);
        backupButton.setBounds (row.removeFromRight (84));
        row.removeFromRight (6);
        exportButton.setBounds (row.removeFromRight (78));
        area.removeFromBottom (6);
        row = area.removeFromBottom (25);
        place (row, addFiles);
        place (row, addFolder);
        place (row, addLink);
        area.removeFromBottom (4);
        row = area.removeFromBottom (22);
        sharedLabel.setBounds (row.removeFromLeft (290));
        toSynth.setBounds (row.removeFromLeft (100));
        toFx.setBounds (row.removeFromLeft (80));
        area.removeFromBottom (6);
        table.setBounds (area.reduced (2));
    }

private:
    std::vector<TextButton*> buttons()
    {
        return { &addFiles, &addFolder, &addLink, &move, &renameButton, &deleteButton, &duplicates, &removePack,
                 &exportButton, &backupButton };
    }

    static void place (Rectangle<int>& row, TextButton& b)
    {
        b.setBounds (row.removeFromLeft (GlyphArrangement_width (b.getButtonText()) + 24));
        row.removeFromLeft (6);
    }
    static int GlyphArrangement_width (const String& s) { return classic::font().getStringWidth (s); }

    int getNumRows() override { return (int) shown.size(); }
    void paintRowBackground (Graphics& g, int, int, int, bool selected) override
    {
        g.fillAll (selected ? classic::pal().selection : classic::pal().window);
    }
    static String cell (const Entry& e, int column)
    {
        return column == 1 ? e.name : column == 2 ? kindName (e.kind) : column == 3 ? e.pack
             : column == 4 ? e.author : column == 5 ? e.style : hostName (e.host);
    }
    void paintCell (Graphics& g, int row, int column, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) shown.size()) return;
        g.setColour (selected ? classic::pal().selectionText : classic::pal().text);
        g.setFont (classic::font());
        g.drawText (cell (shown[(size_t) row], column), 4, 0, w - 6, h, Justification::centredLeft);
    }
    void sortOrderChanged (int, bool) override { filter(); }
    void selectedRowsChanged (int) override { updateEnabled(); }
    void deleteKeyPressed (int) override { if (deleteButton.isEnabled()) askDelete(); }

    void fillPacks()
    {
        const auto current = packBox.getSelectedId() > 1 ? packBox.getText() : String();
        StringArray names;
        for (auto& e : entries) names.addIfNotAlreadyThere (e.pack);
        names.sortNatural();
        packBox.clear (dontSendNotification);
        packBox.addItem ("All packs", 1);
        for (int i = 0; i < names.size(); ++i) packBox.addItem (names[i], i + 2);
        packBox.setSelectedId (names.contains (current) ? names.indexOf (current) + 2 : 1, dontSendNotification);
    }

    bool chosenPackInstalled() const
    {
        if (packBox.getSelectedId() <= 1) return false;
        for (auto& p : library.packs())
            if (p.name == packBox.getText()) return true;
        return false;
    }

    void filter()
    {
        const auto text = search.getText().trim();
        shown.clear();
        for (auto& e : entries)
        {
            if (type.getSelectedId() > 1 && (int) e.kind != type.getSelectedId() - 2) continue;
            if (plugin.getSelectedId() > 1 && (int) e.host != plugin.getSelectedId() - 2) continue;
            if (packBox.getSelectedId() > 1 && e.pack != packBox.getText()) continue;
            if (text.isNotEmpty() && ! (e.name + "\n" + e.author + "\n" + e.style + "\n" + e.pack).containsIgnoreCase (text)) continue;
            shown.push_back (e);
        }
        const int column = table.getHeader().getSortColumnId();
        const bool forwards = table.getHeader().isSortedForwards();
        std::stable_sort (shown.begin(), shown.end(), [column, forwards] (const Entry& a, const Entry& b)
        {
            const int c = cell (a, column).compareNatural (cell (b, column));
            return forwards ? c < 0 : c > 0;
        });
        table.deselectAllRows();
        table.updateContent();
        table.repaint();
        updateEnabled();
    }

    std::vector<Entry> selection() const
    {
        std::vector<Entry> result;
        const auto rows = table.getSelectedRows();
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i] < (int) shown.size()) result.push_back (shown[(size_t) rows[i]]);
        return result;
    }

    Array<Host> sharedHosts() const
    {
        Array<Host> hosts;
        if (toSynth.getToggleState()) hosts.add (Host::synth);
        if (toFx.getToggleState()) hosts.add (Host::fx);
        return hosts;
    }

    // Runs a change and then reads the folders again.
    void change (const String& doing, std::function<String (Library&)> work)
    {
        status.setText (doing, dontSendNotification);
        SafePointer<PresetsTab> safe (this);
        jobs.run (std::move (work), [safe] (String message)
        {
            if (safe == nullptr) return;
            MessageManager::callAsync ([safe, message] { if (safe != nullptr) safe->refresh (message); });
        });
    }

    void add (const Array<File>& files)
    {
        if (files.isEmpty()) return;
        const auto hosts = sharedHosts();
        change ("Adding...", [files, hosts] (Library& l)
        {
            StringArray messages;
            for (auto& f : files)
            {
                Library::Report report;
                const auto result = l.install (f, {}, hosts, report);
                messages.add (result.failed() ? f.getFileName() + ": " + result.getErrorMessage() : report.summary());
            }
            return messages.size() == 1 ? messages[0]
                                        : String (messages.size()) + " items. Last: " + messages[messages.size() - 1];
        });
    }

    void chooseFiles()
    {
        chooser = std::make_unique<FileChooser> ("Add presets, banks or zips", File(),
            "*.zip;*.vitalbank;*.vial*;*.vital;*.vitaltable;*.vitallfo;*.vitalskin;*.wav;*.flac");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::canSelectMultipleItems,
            [safe = SafePointer<PresetsTab> (this)] (const FileChooser& fc) { if (safe != nullptr) safe->add (fc.getResults()); });
    }

    void chooseFolder()
    {
        chooser = std::make_unique<FileChooser> ("Add a folder");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
            [safe = SafePointer<PresetsTab> (this)] (const FileChooser& fc)
            {
                if (safe != nullptr && fc.getResult() != File()) safe->add ({ fc.getResult() });
            });
    }

    void askLink()
    {
        SafePointer<PresetsTab> safe (this);
        askText (this, "Add from a link", "A zip, bank or preset file, or a GitHub repository. Only add what you trust.",
                 {}, [safe] (String url)
        {
            if (safe == nullptr || url.isEmpty()) return;
            const auto hosts = safe->sharedHosts();
            safe->change ("Downloading...", [url, hosts] (Library& l)
            {
                const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallink", "");
                File file;
                auto result = downloadLink (url, temp, file);
                Library::Report report;
                if (result.wasOk())
                    result = l.install (file, file.hasFileExtension ("zip;vitalbank") ? file.getFileNameWithoutExtension()
                                                                                      : String(), hosts, report, {}, {}, url);
                temp.deleteRecursively();
                return result.failed() ? result.getErrorMessage() : report.summary();
            });
        });
    }

    static String done (const Result& r, const String& message) { return r.failed() ? r.getErrorMessage() : message; }

    void askMove()
    {
        SafePointer<PresetsTab> safe (this);
        const auto items = selection();
        askText (this, "Move to pack", "Name of a new or existing pack (User is your own folder).", items.front().pack,
                 [safe, items] (String name)
        {
            if (safe == nullptr || name.isEmpty()) return;
            safe->change ("Moving...", [items, name] (Library& l) { return done (l.moveToPack (items, name), "Moved."); });
        });
    }

    void askRename()
    {
        SafePointer<PresetsTab> safe (this);
        const auto items = selection();
        askText (this, "Rename", "New name:", items.front().name, [safe, items] (String name)
        {
            if (safe == nullptr || name.isEmpty()) return;
            safe->change ("Renaming...", [items, name] (Library& l) { return done (l.rename (items.front(), name), "Renamed."); });
        });
    }

    void confirm (const String& title, const String& message, const String& yes, std::function<void()> then)
    {
        AlertWindow::showAsync (MessageBoxOptions().withTitle (title).withMessage (message).withButton (yes)
                                    .withButton ("Cancel").withAssociatedComponent (this),
                                [then] (int result) { if (result == 1) then(); });
    }

    void askDelete()
    {
        const auto items = selection();
        if (items.empty()) return;
        SafePointer<PresetsTab> safe (this);
        confirm ("Delete", "Delete " + (items.size() == 1 ? "\"" + items[0].name + "\"" : String ((int) items.size()) + " files")
                               + "? They go to the bin if the system has one.", "Delete",
                 [safe, items]
                 {
                     if (safe != nullptr)
                         safe->change ("Deleting...", [items] (Library& l) { return done (l.remove (items), "Deleted."); });
                 });
    }

    void askRemovePack()
    {
        const auto name = packBox.getText();
        SafePointer<PresetsTab> safe (this);
        confirm ("Remove pack", "Remove what VialLauncher installed as \"" + name + "\"? Files you changed are kept.", "Remove",
                 [safe, name]
                 {
                     if (safe != nullptr)
                         safe->change ("Removing...", [name] (Library& l)
                         {
                             int kept = 0;
                             const auto r = l.removePack (name, kept);
                             return done (r, kept > 0 ? "Removed. " + String (kept) + " changed file(s) were kept." : "Removed.");
                         });
                 });
    }

    void findDuplicates()
    {
        status.setText ("Comparing...", dontSendNotification);
        auto found = std::make_shared<std::vector<Entry>>();
        const auto candidates = shown;
        SafePointer<PresetsTab> safe (this);
        jobs.run ([found, candidates] (Library&) { *found = Library::duplicates (candidates); return String(); },
                  [safe, found] (String)
                  {
                      if (safe == nullptr) return;
                      SparseSet<int> rows;
                      for (auto& d : *found)
                          for (int i = 0; i < (int) safe->shown.size(); ++i)
                              if (safe->shown[(size_t) i].file == d.file) rows.addRange ({ i, i + 1 });
                      safe->table.setSelectedRows (rows);
                      safe->status.setText (found->empty() ? String ("No duplicates in this list.")
                                                           : String ((int) found->size()) + " extra copies selected.",
                                            dontSendNotification);
                      safe->updateEnabled();
                  });
    }

    void chooseSave (const String& title, const String& name, const String& extension, std::function<void (File)> then)
    {
        chooser = std::make_unique<FileChooser> (title, File::getSpecialLocation (File::userDocumentsDirectory)
                                                            .getChildFile (name + "." + extension), "*." + extension);
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::warnAboutOverwriting,
            [extension, then] (const FileChooser& fc)
            {
                if (fc.getResult() != File()) then (fc.getResult().withFileExtension (extension));
            });
    }

    void chooseExport()
    {
        const auto items = table.getNumSelectedRows() > 0 ? selection() : shown;
        SafePointer<PresetsTab> safe (this);
        chooseSave ("Export a bank", "My bank", "vitalbank", [safe, items] (File target)
        {
            if (safe != nullptr)
                safe->change ("Exporting...", [items, target] (Library& l)
                {
                    return done (l.exportBank (items, target), "Exported " + target.getFileName() + ".");
                });
        });
    }

    void chooseBackup()
    {
        SafePointer<PresetsTab> safe (this);
        chooseSave ("Back up everything", "Vial backup " + Time::getCurrentTime().formatted ("%Y-%m-%d"), "zip",
                    [safe] (File target)
        {
            if (safe != nullptr)
                safe->change ("Backing up...", [target] (Library& l)
                {
                    return done (l.backup (target), "Saved " + target.getFileName() + ". Add it on any computer to restore.");
                });
        });
    }

    Library& library;
    Jobs& jobs;
    std::vector<Entry> entries, shown;
    TextEditor search;
    ComboBox type, plugin, packBox;
    TableListBox table;
    Label sharedLabel, status;
    ToggleButton toSynth { "VialSynth" }, toFx { "VialFX" };
    TextButton addFiles { "Add files..." }, addFolder { "Add folder..." }, addLink { "Add link..." },
               move { "Move..." }, renameButton { "Rename..." }, deleteButton { "Delete" }, duplicates { "Duplicates" },
               removePack { "Remove pack" }, exportButton { "Export..." }, backupButton { "Back up..." };
    std::unique_ptr<FileChooser> chooser;
};

//==============================================================================
class CatalogTab : public Component, private ListBoxModel, private Thread
{
public:
    CatalogTab (Library& l, Jobs& j, File localCatalog)
        : Thread ("catalog"), library (l), jobs (j), local (std::move (localCatalog))
    {
        list.setModel (this);
        list.setRowHeight (38);
        addAndMakeVisible (list);
        for (auto* b : { &refreshButton, &installButton, &removeButton }) addAndMakeVisible (b);
        refreshButton.onClick = [this] { load(); };
        installButton.onClick = [this] { install(); };
        removeButton.onClick = [this] { removeSelected(); };
        for (auto* lab : { &detail, &status })
        {
            lab->setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (lab);
        }
        detail.setJustificationType (Justification::topLeft);
    }
    ~CatalogTab() override { stopThread (30000); }

    std::function<void()> onInstalled;

    void load()
    {
        if (isThreadRunning()) return;
        status.setText ("Reading the catalog...", dontSendNotification);
        startThread();
    }

    void updateEnabled()
    {
        const auto* p = selected();
        const auto* r = p != nullptr ? record (*p) : nullptr;
        const bool idle = ! jobs.busy() && library.isReadable();
        installButton.setEnabled (idle && p != nullptr && (r == nullptr || r->version != p->version));
        installButton.setButtonText (r != nullptr && r->version != p->version ? "Update" : "Install");
        removeButton.setEnabled (idle && r != nullptr);
        detail.setText (p != nullptr ? p->description : String(), dontSendNotification);
        list.repaint();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (classic::pal().face);
        sunken (g, list);
        classic::bevel (g, status.getBounds(), true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8);
        status.setBounds (area.removeFromBottom (22));
        area.removeFromBottom (6);
        auto row = area.removeFromBottom (25);
        refreshButton.setBounds (row.removeFromLeft (90));
        installButton.setBounds (row.removeFromRight (110));
        row.removeFromRight (6);
        removeButton.setBounds (row.removeFromRight (90));
        area.removeFromBottom (6);
        detail.setBounds (area.removeFromBottom (60));
        area.removeFromBottom (6);
        list.setBounds (area.reduced (2));
    }

private:
    void run() override
    {
        auto found = std::make_shared<std::vector<CatalogPack>>();
        auto result = Result::ok();
        if (local != File()) { if (! parsePresetCatalog (local.loadFileAsString(), *found)) result = Result::fail ("Unreadable catalog."); }
        else result = fetchPresetCatalog (*found);
        SafePointer<CatalogTab> safe (this);
        MessageManager::callAsync ([safe, found, result]
        {
            if (safe == nullptr) return;
            safe->packs = std::move (*found);
            safe->list.updateContent();
            safe->status.setText (result.failed() ? result.getErrorMessage()
                                    : safe->packs.empty() ? "The catalog is empty so far."
                                                          : String ((int) safe->packs.size()) + " pack(s).", dontSendNotification);
            safe->updateEnabled();
        });
    }

    int getNumRows() override { return (int) packs.size(); }
    void paintListBoxItem (int row, Graphics& g, int w, int h, bool isSelected) override
    {
        if (row < 0 || row >= (int) packs.size()) return;
        const auto& p = packs[(size_t) row];
        const auto* r = record (p);
        g.fillAll (isSelected ? classic::pal().selection : classic::pal().window);
        g.setColour (isSelected ? classic::pal().selectionText : classic::pal().text);
        g.setFont (classic::font (true));
        g.drawText (p.name, 6, 2, w - 8, h / 2, Justification::centredLeft);
        g.setFont (classic::font());
        String line = p.author.isNotEmpty() ? "by " + p.author + "   " : String();
        line << p.version << (r == nullptr ? "" : r->version != p.version ? "   (update available)" : "   (installed)");
        g.drawText (line, 6, h / 2 - 1, w - 8, h / 2, Justification::centredLeft);
    }
    void selectedRowsChanged (int) override { updateEnabled(); }

    const CatalogPack* selected() const
    {
        const int row = list.getSelectedRow();
        return row >= 0 && row < (int) packs.size() ? &packs[(size_t) row] : nullptr;
    }

    // Only read while no job is changing the records.
    const PackRecord* record (const CatalogPack& p) const
    {
        if (jobs.busy()) return nullptr;
        for (auto& r : library.packs())
            if (r.catalogId == p.id) return &r;
        return nullptr;
    }

    void finish (const String& message)
    {
        status.setText (message, dontSendNotification);
        SafePointer<CatalogTab> safe (this);
        MessageManager::callAsync ([safe]
        {
            if (safe == nullptr) return;
            safe->updateEnabled();
            if (safe->onInstalled) safe->onInstalled();
        });
    }

    void install()
    {
        const auto* p = selected();
        if (p == nullptr) return;
        const auto pack = *p;
        const auto* r = record (pack);
        const auto oldName = r != nullptr ? r->name : String();
        status.setText ("Installing " + pack.name + "...", dontSendNotification);
        SafePointer<CatalogTab> safe (this);
        jobs.run ([pack, oldName] (Library& l)
        {
            const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("vialcatalog", "");
            File file;
            auto result = downloadLink (pack.url, temp, file, pack.sha256);   // the old version stays until this worked
            Library::Report report;
            int kept = 0;
            if (result.wasOk() && oldName.isNotEmpty()) result = l.removePack (oldName, kept);
            if (result.wasOk())
                result = l.install (file, pack.name, { Host::synth, Host::fx }, report, pack.id, pack.version, pack.url);
            temp.deleteRecursively();
            return result.failed() ? result.getErrorMessage() : report.summary();
        }, [safe] (String message) { if (safe != nullptr) safe->finish (message); });
    }

    void removeSelected()
    {
        const auto* p = selected();
        const auto* r = p != nullptr ? record (*p) : nullptr;
        if (r == nullptr) return;
        const auto name = r->name;
        SafePointer<CatalogTab> safe (this);
        AlertWindow::showAsync (MessageBoxOptions().withTitle ("Remove pack")
                                    .withMessage ("Remove \"" + name + "\"? Files you changed are kept.")
                                    .withButton ("Remove").withButton ("Cancel").withAssociatedComponent (this),
                                [safe, name] (int result)
        {
            if (result != 1 || safe == nullptr) return;
            safe->jobs.run ([name] (Library& l)
            {
                int kept = 0;
                const auto res = l.removePack (name, kept);
                return res.failed() ? res.getErrorMessage() : String ("Removed.");
            }, [safe] (String message) { if (safe != nullptr) safe->finish (message); });
        });
    }

    Library& library;
    Jobs& jobs;
    File local;
    std::vector<CatalogPack> packs;
    ListBox list;
    Label detail, status;
    TextButton refreshButton { "Refresh" }, installButton { "Install" }, removeButton { "Remove" };
};
} // namespace libraryui
