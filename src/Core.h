#pragma once
#include <JuceHeader.h>

// Everything that is not user interface: the product list, GitHub releases and installing files.
namespace vial {

enum class Os { windows, mac, linux_ };
Os currentOs();

struct Product {
    juce::String id, name, repo;          // repo is under github.com/asanielofficial
    juce::StringArray plugins;            // file names without extension
    juce::StringArray formats (Os) const; // "vst3", "clap", "component", "lv2", "standalone"
};
const std::vector<Product>& catalog();
juce::String formatLabel (const juce::String& format);
// Name on disk, for example "VialSynth.vst3", or "VialSynth.exe" for the standalone app on Windows.
juce::String itemFileName (const juce::String& plugin, const juce::String& format, Os);

struct Asset { juce::String name, url, sha256; juce::int64 size = 0; };
// version is the tag without its "v"; for a nightly pre-release it is "nightly-" and the date.
struct Release
{
    juce::String version;
    std::vector<Asset> assets;
    bool nightly = false;
    // Plugin names this release contains, from its optional "effects.json" asset (empty and unknown if it has none).
    std::vector<juce::String> effects;
    bool effectsKnown = false;
};

bool parseRelease (const juce::String& json, Release& out, juce::String& error);
// Every release of a repository (a JSON array, or a single release): stable ones newest first, then the nightly, if any.
bool parseReleases (const juce::String& json, std::vector<Release>& out, juce::String& error);
// The archive that holds `format` for this product and OS, or nullptr.
const Asset* findAsset (const Release&, const Product&, Os, const juce::String& format);
bool isTrustedUrl (const juce::String& url, const Product&);

// The shared folder for all users (writing there usually needs administrator rights), and the per-user one.
juce::File systemPluginFolder (const juce::String& format);
juce::File userPluginFolder (const juce::String& format);

// The launcher's own releases.
extern const char* const launcherRepo;
extern const char* const launcherDownloadPage;
bool isNewerVersion (const juce::String& candidate, const juce::String& current);

struct Item { juce::String product, plugin, format, version; juce::File path; };

// Record of what the launcher installed. Uninstall only ever touches these.
class Manifest {
public:
    explicit Manifest (juce::File file);
    const Item* find (const juce::String& product, const juce::String& plugin, const juce::String& format) const;
    bool put (const Item&);
    bool remove (const juce::String& product, const juce::String& plugin, const juce::String& format);
    bool isReadable() const { return readable; }
private:
    bool save() const;
    juce::File file;
    std::vector<Item> items;
    bool readable = true;
};

juce::Result extractArchive (const juce::File& archive, const juce::File& destination);
// Finds a file or bundle folder by name anywhere in an extracted archive.
juce::File findItem (const juce::File& root, const juce::String& fileName);
// Copies source to target, restoring the previous version if anything fails.
juce::Result replaceItem (const juce::File& source, const juce::File& target);

// One change on disk: copy source over target, or remove target when source is empty.
// A removal is skipped if target turns out to be the same file as keep (two paths to one folder).
struct FileOp { juce::File source, target, keep; };

// Only files named after a catalogue plugin are ever written or deleted.
juce::Result applyOp (const FileOp&);
bool canWriteIn (const juce::File& folder);
bool needsAdmin (const FileOp&);

// Hand-over to the copy of the launcher that runs with administrator rights.
bool writePlan (const juce::File&, const std::vector<FileOp>&);
int runPlan (const juce::File&, juce::String* firstError = nullptr); // how many operations succeeded   // applies in order, stops at the first failure, returns how many succeeded
constexpr int helperExitBase = 1000; // the helper exits with this plus that count

// effects.json: {"effects":[{"name":"Vial Chorus"},...]} (a plain list of names also works).
bool parseEffectNames (const juce::String& json, std::vector<juce::String>& names);
// Downloads the release's effects.json, if it has one, into release.effects.
juce::Result fetchEffects (Release& release, const Product& product);
juce::Result fetchReleases (const juce::String& repo, std::vector<Release>& out);
juce::Result fetchLatestRelease (const juce::String& repo, Release& out);
juce::Result download (const Asset&, const Product&, const juce::File& destination,
                       std::function<bool (double)> progress);   // return false to cancel
}
