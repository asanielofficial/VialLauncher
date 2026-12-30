#pragma once
#include <JuceHeader.h>
#include <set>

// Presets and the other content VialSynth and VialFX read from their data folders: installing, listing and organizing it.
// Each installed pack is a folder of its own in a data folder (the plugins look for Presets, Wavetables and so on in every
// folder there), so nothing in the plugins has to change.
namespace vial {

enum class Kind { preset, wavetable, sample, lfo, warp, skin };
enum class Host { synth, fx };
juce::String kindName (Kind);
juce::String hostName (Host);

struct Folders
{
    juce::File synth, fx;
    const juce::File& get (Host h) const { return h == Host::synth ? synth : fx; }
};
// The plugins' data folders: what their settings name, otherwise their default.
Folders dataFolders();

// Where one file of a pack goes. `path` is its place in the archive or folder it came from.
struct Placement { Kind kind; juce::Array<Host> hosts; juce::String subPath; };
// False for files that are not Vial content. `shared` are the plugins that get content both can read.
bool classify (const juce::String& path, const juce::Array<Host>& shared, Placement& out);
juce::String safePackName (const juce::String& name);

struct Entry
{
    juce::File file;
    Kind kind = Kind::preset;
    Host host = Host::synth;
    juce::String name, pack, author, style;
};

struct PackRecord
{
    struct File { juce::File file; juce::String sha256; };
    juce::String name, source, version, catalogId;
    std::vector<File> files;
};

class Library
{
public:
    Library (Folders, juce::File recordFile);

    const Folders& folders() const { return dirs; }
    const std::vector<PackRecord>& packs() const { return records; }
    bool isReadable() const { return readable; }
    std::vector<Entry> scan() const;

    struct Report { int added = 0, same = 0, renamed = 0, skipped = 0; juce::String pack; juce::String summary() const; };

    // A preset or other content file, a folder, a .zip or a .vitalbank.
    juce::Result install (const juce::File& source, juce::String packName, const juce::Array<Host>& shared,
                          Report&, const juce::String& catalogId = {}, const juce::String& version = {},
                          const juce::String& sourceText = {});
    // Deletes the files the pack installed, except those changed since (counted in `kept`).
    juce::Result removePack (const juce::String& name, int& kept);
    juce::Result moveToPack (const std::vector<Entry>&, const juce::String& pack);
    juce::Result rename (const Entry&, const juce::String& newName);
    juce::Result remove (const std::vector<Entry>&);   // to the system's bin where there is one
    // Files with the same contents as one listed before them (for the same plugin).
    static std::vector<Entry> duplicates (const std::vector<Entry>&);
    // A bank the plugins can import.
    juce::Result exportBank (const std::vector<Entry>&, const juce::File& target) const;
    // Everything in both data folders; installing the file again puts back what is missing.
    juce::Result backup (const juce::File& target) const;

private:
    juce::Result restore (const juce::File& root, Report&);
    void fileMoved (const juce::File& from, const juce::File& to);
    bool save() const;
    juce::File hostRoot (const juce::File&) const;

    Folders dirs;
    juce::File recordFile;
    std::vector<PackRecord> records;
    bool readable = true;
};

// The curated list of preset packs: {"packs":[{"id","name","author","description","version","url","sha256"}]}
struct CatalogPack { juce::String id, name, author, description, version, url, sha256; };
bool parsePresetCatalog (const juce::String& json, std::vector<CatalogPack>& out);
extern const char* const presetCatalogUrl;
juce::Result fetchPresetCatalog (std::vector<CatalogPack>& out);

// Links: https only, and never the original synth's own sites.
juce::Result checkLink (const juce::String& url);
// A GitHub repository page becomes its zip download; `fileName` gets the name to save under.
juce::String downloadAddress (const juce::String& url, juce::String& fileName);
juce::Result downloadLink (const juce::String& url, const juce::File& folder, juce::File& downloaded,
                           const juce::String& sha256 = {});
}
