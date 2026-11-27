#pragma once
#include <JuceHeader.h>

// Everything that is not user interface: the product list, GitHub releases and installing files.
namespace vial {

enum class Os { windows, mac, linux_ };
Os currentOs();

struct Product {
    juce::String id, name, repo;          // repo is under github.com/asanielofficial
    juce::StringArray plugins;            // file names without extension
    juce::StringArray formats (Os) const; // "vst3", "clap", "component", "lv2"
};
const std::vector<Product>& catalog();
juce::String formatLabel (const juce::String& format);

struct Asset { juce::String name, url, sha256; juce::int64 size = 0; };
struct Release { juce::String version; std::vector<Asset> assets; };

bool parseRelease (const juce::String& json, Release& out, juce::String& error);
// The archive that holds `format` for this product and OS, or nullptr.
const Asset* findAsset (const Release&, const Product&, Os, const juce::String& format);
bool isTrustedUrl (const juce::String& url, const Product&);

juce::File defaultPluginFolder (const juce::String& format);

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
// Finds "<plugin>.<format>" (file or bundle folder) anywhere in an extracted archive.
juce::File findPlugin (const juce::File& root, const juce::String& plugin, const juce::String& format);
// Copies source to target, restoring the previous version if anything fails.
juce::Result replaceItem (const juce::File& source, const juce::File& target);
juce::Result uninstall (Manifest&, const juce::String& product, const juce::String& plugin, const juce::String& format);

juce::Result fetchLatestRelease (const Product&, Release& out);
juce::Result download (const Asset&, const Product&, const juce::File& destination,
                       std::function<bool (double)> progress);   // return false to cancel
}
