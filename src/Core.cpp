#include "Core.h"

using namespace juce;

namespace vial {

Os currentOs()
{
   #if JUCE_WINDOWS
    return Os::windows;
   #elif JUCE_MAC
    return Os::mac;
   #else
    return Os::linux_;
   #endif
}

StringArray Product::formats (Os os) const
{
    StringArray f { "vst3", "clap" };
    if (os == Os::mac) f.add ("component");
    if (id != "vialsynth" || os == Os::linux_) f.add ("lv2"); // VialSynth has LV2 on Linux only
    if (id == "vialsynth") f.add ("standalone");
    return f;
}

const std::vector<Product>& catalog()
{
    static const std::vector<Product> products {
        { "vialsynth", "VialSynth", "vialsynth", { "VialSynth" } },
        { "vialfx",    "VialFX",    "vialfx",    { "VialFX" } },
        { "bundle",    "VialFX-Bundle", "vialfx-bundle",
          { "Vial Chorus", "Vial Compressor", "Vial Delay", "Vial Distortion", "Vial EQ", "Vial Filter",
            "Vial Flanger", "Vial Phaser", "Vial Reverb", "Vial Pitch Shifter", "Vial Utility",
            "Vial Freq Shifter", "Vial Vibrato", "Vial Tremolo", "Vial Morph", "Vial Resonator", "Vial Ultracomb" } } };
    return products;
}

String formatLabel (const String& f)
{
    return f == "component" ? "AU" : f == "standalone" ? "App" : f.toUpperCase();
}

String itemFileName (const String& plugin, const String& format, Os os)
{
    if (format != "standalone") return plugin + "." + format;
    return os == Os::windows ? plugin + ".exe" : os == Os::mac ? plugin + ".app" : plugin;
}

const char* const launcherRepo = "viallauncher";
const char* const launcherDownloadPage = "https://github.com/asanielofficial/viallauncher/releases/latest";

bool isNewerVersion (const String& candidate, const String& current)
{
    const auto a = StringArray::fromTokens (candidate.trimCharactersAtStart ("vV"), ".", "");
    const auto b = StringArray::fromTokens (current.trimCharactersAtStart ("vV"), ".", "");
    for (int i = 0; i < jmax (a.size(), b.size()); ++i)
    {
        const int x = a[i].getIntValue(), y = b[i].getIntValue(); // a missing part counts as 0
        if (x != y) return x > y;
    }
    return false;
}

bool parseRelease (const String& json, Release& out, String& error)
{
    var root;
    if (JSON::parse (json, root).failed() || ! root.isObject()) { error = "GitHub sent an unreadable reply."; return false; }

    out = {};
    out.version = root["tag_name"].toString().trimCharactersAtStart ("vV");
    out.nightly = static_cast<bool> (root["prerelease"]) || root["tag_name"].toString() == "nightly";
    if (out.nightly && out.version.isNotEmpty())
        out.version = "nightly-" + root["published_at"].toString().substring (0, 10);
    if (out.version.isEmpty())
    {
        error = root["message"].toString();
        if (error.isEmpty()) error = "No release found.";
        return false;
    }

    if (auto* list = root["assets"].getArray())
        for (auto& a : *list)
        {
            Asset asset { a["name"].toString(), a["browser_download_url"].toString(), {}, (int64) a["size"] };
            auto digest = a["digest"].toString();
            if (digest.startsWith ("sha256:")) asset.sha256 = digest.substring (7).toLowerCase();
            out.assets.push_back (asset);
        }
    return true;
}

bool parseReleases (const String& json, std::vector<Release>& out, String& error)
{
    var root;
    if (JSON::parse (json, root).failed()) { error = "GitHub sent an unreadable reply."; return false; }

    out.clear();
    if (auto* list = root.getArray())   // (isObject() is also true for an array)
    {
        for (auto& item : *list)
            if (! static_cast<bool> (item["draft"]) && ! item["tag_name"].toString().isEmpty())
            {
                Release r;
                String ignored;
                if (parseRelease (JSON::toString (item), r, ignored)) out.push_back (r);
            }
    }
    else
    {
        Release one;
        if (! parseRelease (json, one, error)) return false;
        out.push_back (one);
    }

    std::stable_sort (out.begin(), out.end(), [] (const Release& a, const Release& b)
    {
        if (a.nightly != b.nightly) return b.nightly;          // nightly last
        return ! a.nightly && isNewerVersion (a.version, b.version);
    });
    // One nightly is enough: it is replaced in place on every build.
    bool seen = false;
    out.erase (std::remove_if (out.begin(), out.end(), [&seen] (const Release& r)
               { const bool drop = r.nightly && seen; seen = seen || r.nightly; return drop; }), out.end());
    if (out.empty()) { error = "No release found."; return false; }
    return true;
}

// Nightly builds are named differently from stable ones (see the products' Nightly release workflows):
// "VialSynth-nightly-<date>-<commit>-<os>-<format>.zip" and, for the bundle, "VialFX-Bundle-<version>-<os>.zip".
static const Asset* findNightlyAsset (const Release& release, const Product& product, const String& osName,
                                      Os os, const String& format)
{
    const bool bundle = product.id == "bundle";
    const auto prefix = bundle ? product.name + "-" : product.name + "-nightly-";
    const auto suffix = bundle ? "-" + osName + (os == Os::linux_ ? ".tar.gz" : ".zip")
                               : "-" + osName + "-" + (format == "component" ? String ("au") : format) + ".zip";
    for (auto& asset : release.assets)
        if (asset.name.startsWith (prefix) && asset.name.endsWith (suffix)
              && ! (bundle && asset.name.containsIgnoreCase ("setup")))
            return &asset;
    return nullptr;
}

const Asset* findAsset (const Release& release, const Product& product, Os os, const String& format)
{
    const String osName = os == Os::windows ? "windows" : os == Os::mac ? "macos" : "linux";
    if (release.nightly) return findNightlyAsset (release, product, osName, os, format);
    const auto stem = product.name + "-" + release.version + "-" + osName;

    // The bundle ships one archive per OS with every format in it; the others ship one per format.
    StringArray names;
    if (product.id == "bundle")
        names.add (stem + (os == Os::linux_ ? ".tar.gz" : ".zip"));
    else
        names.add (stem + "-" + (format == "component" ? String ("au") : format) + ".zip");

    for (auto& asset : release.assets)
        if (names.contains (asset.name, true))
            return &asset;
    return nullptr;
}

bool isTrustedUrl (const String& url, const Product& product)
{
    return url.startsWith ("https://github.com/asanielofficial/" + product.repo + "/releases/download/")
        && ! url.contains ("..");
}

static String pluginSubfolder (const String& format)
{
    return format == "component" ? "Components" : format.toUpperCase();
}

static File windowsFolder (const char* variable, const File& fallback)
{
    return File (SystemStats::getEnvironmentVariable (variable, fallback.getFullPathName()));
}

File userPluginFolder (const String& format)
{
    const auto home = File::getSpecialLocation (File::userHomeDirectory);
    const bool app = format == "standalone";

    switch (currentOs())
    {
        case Os::windows:
        {
            if (format == "lv2") // LV2's per-user folder is in the roaming profile
                return windowsFolder ("APPDATA", home.getChildFile ("AppData/Roaming")).getChildFile ("LV2");
            const auto programs = windowsFolder ("LOCALAPPDATA", home.getChildFile ("AppData/Local")).getChildFile ("Programs");
            return app ? programs.getChildFile ("VialSynth")
                       : programs.getChildFile ("Common").getChildFile (pluginSubfolder (format));
        }
        case Os::mac:
            return app ? home.getChildFile ("Applications")
                       : home.getChildFile ("Library/Audio/Plug-Ins").getChildFile (pluginSubfolder (format));
        case Os::linux_:
            break;
    }
    return home.getChildFile (app ? String (".local/bin") : "." + format);
}

File systemPluginFolder (const String& format)
{
    const bool app = format == "standalone";

    switch (currentOs())
    {
        case Os::windows:
            if (app)
                return windowsFolder ("ProgramFiles", File ("C:\\Program Files")).getChildFile ("VialSynth");
            return windowsFolder ("CommonProgramFiles", File ("C:\\Program Files\\Common Files"))
                       .getChildFile (pluginSubfolder (format));
        case Os::mac:
            return app ? File ("/Applications") : File ("/Library/Audio/Plug-Ins").getChildFile (pluginSubfolder (format));
        case Os::linux_:
            break;
    }
    return app ? File ("/usr/local/bin") : File ("/usr/lib").getChildFile (format);
}

//==============================================================================
Manifest::Manifest (File f) : file (std::move (f))
{
    if (! file.existsAsFile()) return;

    var root;
    if (JSON::parse (file.loadFileAsString(), root).failed() || ! root.isArray()) { readable = false; return; }

    for (auto& v : *root.getArray())
        if (File::isAbsolutePath (v["path"].toString()))
            items.push_back ({ v["product"].toString(), v["plugin"].toString(), v["format"].toString(),
                               v["version"].toString(), File (v["path"].toString()) });
}

const Item* Manifest::find (const String& product, const String& plugin, const String& format) const
{
    for (auto& i : items)
        if (i.product == product && i.plugin == plugin && i.format == format)
            return &i;
    return nullptr;
}

bool Manifest::put (const Item& item)
{
    remove (item.product, item.plugin, item.format);
    items.push_back (item);
    return save();
}

bool Manifest::remove (const String& product, const String& plugin, const String& format)
{
    items.erase (std::remove_if (items.begin(), items.end(), [&] (const Item& i)
                 { return i.product == product && i.plugin == plugin && i.format == format; }), items.end());
    return save();
}

bool Manifest::save() const
{
    if (! readable) return false; // never overwrite a record we could not read

    Array<var> list;
    for (auto& i : items)
    {
        auto* o = new DynamicObject();
        o->setProperty ("product", i.product);
        o->setProperty ("plugin",  i.plugin);
        o->setProperty ("format",  i.format);
        o->setProperty ("version", i.version);
        o->setProperty ("path",    i.path.getFullPathName());
        list.add (var (o));
    }
    return file.getParentDirectory().createDirectory().wasOk() && file.replaceWithText (JSON::toString (var (list)));
}

//==============================================================================
Result extractArchive (const File& archive, const File& destination)
{
    if (destination.createDirectory().failed())
        return Result::fail ("Cannot create a temporary folder.");

    if (archive.getFileName().endsWithIgnoreCase (".tar.gz"))
    {
        ChildProcess tar; // tar itself refuses absolute and ".." paths
        if (! tar.start (StringArray { "tar", "-xzf", archive.getFullPathName(), "-C", destination.getFullPathName() }))
            return Result::fail ("Could not run tar.");
        const auto output = tar.readAllProcessOutput();
        tar.waitForProcessToFinish (60000);
        return tar.getExitCode() == 0 ? Result::ok() : Result::fail ("Unpacking failed: " + output);
    }

    ZipFile zip (archive);
    if (zip.getNumEntries() == 0)
        return Result::fail ("The download is not a valid zip file.");

    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto name = zip.getEntry (i)->filename.replaceCharacter ('\\', '/');
        if (name.startsWithChar ('/') || name.containsChar (':') || StringArray::fromTokens (name, "/", "").contains (".."))
            return Result::fail ("The archive contains an unsafe path: " + name);
        if (zip.getEntry (i)->isSymbolicLink)
            return Result::fail ("The archive contains a link, which is not supported: " + name);

        const auto result = zip.uncompressEntry (i, destination);
        if (result.failed()) return result;
    }
    return Result::ok();
}

File findItem (const File& root, const String& fileName)
{
    for (auto& child : root.findChildFiles (File::findFilesAndDirectories, false))
    {
        if (child.getFileName() == "__MACOSX") continue; // macOS zip metadata
        if (child.getFileName().equalsIgnoreCase (fileName)) return child;
        if (child.isDirectory())
        {
            const auto found = findItem (child, fileName);
            if (found.exists()) return found;
        }
    }
    return {};
}

static bool copyItem (const File& from, const File& to)
{
    return from.isDirectory() ? from.copyDirectoryTo (to) : from.copyFileTo (to);
}

Result replaceItem (const File& source, const File& target)
{
    if (! source.exists()) return Result::fail ("Missing from the download: " + source.getFileName());
    if (target.getParentDirectory().createDirectory().failed())
        return Result::fail ("Cannot create " + target.getParentDirectory().getFullPathName());

    // Staged next to the target so the final step is a rename. The suffix keeps hosts from scanning it.
    const auto staged = target.getSiblingFile (target.getFileName() + ".new");
    const auto backup = target.getSiblingFile (target.getFileName() + ".old");
    staged.deleteRecursively();
    backup.deleteRecursively();

    if (! copyItem (source, staged))
    {
        staged.deleteRecursively();
        return Result::fail ("Cannot write to " + target.getParentDirectory().getFullPathName());
    }

   #if ! JUCE_WINDOWS
    for (auto& binary : staged.getChildFile ("Contents/MacOS").findChildFiles (File::findFiles, false))
        binary.setExecutePermission (true);
    if (staged.existsAsFile() && target.getFileExtension().isEmpty()) // the Linux standalone app
        staged.setExecutePermission (true);
   #endif

    const bool hadOld = target.exists();
    if (hadOld && ! target.moveFileTo (backup))
    {
        staged.deleteRecursively();
        return Result::fail ("Cannot replace " + target.getFileName() + ". Close your DAW and try again.");
    }
    if (! staged.moveFileTo (target))
    {
        if (hadOld) backup.moveFileTo (target);
        staged.deleteRecursively();
        return Result::fail ("Cannot install " + target.getFileName());
    }
    backup.deleteRecursively();
    return Result::ok();
}

static bool isPluginFileName (const String& fileName)
{
    for (auto& product : catalog())
        for (auto& format : product.formats (currentOs()))
            for (auto& plugin : product.plugins)
                if (fileName.equalsIgnoreCase (itemFileName (plugin, format, currentOs())))
                    return true;
    return false;
}

Result applyOp (const FileOp& op)
{
    const auto name = op.target.getFileName();
    if (! isPluginFileName (name) || (op.source != File() && ! op.source.getFileName().equalsIgnoreCase (name)))
        return Result::fail ("Refusing to touch an unexpected path: " + op.target.getFullPathName());

    if (op.source != File())
        return replaceItem (op.source, op.target);

    if (! op.target.exists() || (op.keep.exists() && op.keep.getFileIdentifier() == op.target.getFileIdentifier()))
        return Result::ok();
    return op.target.deleteRecursively() ? Result::ok()
                                         : Result::fail ("Cannot remove " + op.target.getFullPathName() + ". Close your DAW and try again.");
}

bool canWriteIn (const File& folder)
{
    auto existing = folder;
    while (! existing.exists() && existing != existing.getParentDirectory())
        existing = existing.getParentDirectory();

    // Permission flags are unreliable on Windows, so try it.
    const auto probe = existing.getNonexistentChildFile (".viallauncher-probe", ".tmp", false);
    const bool ok = probe.create().wasOk();
    probe.deleteFile();
    return ok;
}

bool needsAdmin (const FileOp& op)
{
    return ! canWriteIn (op.target.getParentDirectory());
}

bool writePlan (const File& file, const std::vector<FileOp>& ops)
{
    Array<var> list;
    for (auto& op : ops)
    {
        auto* o = new DynamicObject();
        auto path = [] (const File& f) { return f == File() ? String() : f.getFullPathName(); };
        o->setProperty ("source", path (op.source));
        o->setProperty ("target", path (op.target));
        o->setProperty ("keep",   path (op.keep));
        list.add (var (o));
    }
    return file.replaceWithText (JSON::toString (var (list)));
}

int runPlan (const File& file, String* firstError)
{
    var root;
    if (JSON::parse (file.loadFileAsString(), root).failed() || ! root.isArray()) return 0;

    int done = 0;
    for (auto& v : *root.getArray())
    {
        auto path = [&v] (const char* key)
        {
            const auto text = v[key].toString();
            return File::isAbsolutePath (text) ? File (text) : File();
        };
        const FileOp op { path ("source"), path ("target"), path ("keep") };
        // A source that was given but is not usable must not turn into a removal.
        if (v["source"].toString().isNotEmpty() && op.source == File())
        {
            if (firstError != nullptr) *firstError = "The plan holds an unusable path.";
            break;
        }
        const auto result = applyOp (op);
        if (result.failed())
        {
            if (firstError != nullptr) *firstError = result.getErrorMessage();
            break;
        }
        ++done;
    }
    return done;
}

//==============================================================================
static std::unique_ptr<InputStream> open (const String& url, int& status)
{
    return URL (url).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                            .withExtraHeaders ("User-Agent: VialLauncher\r\n")
                                            .withConnectionTimeoutMs (15000)
                                            .withNumRedirectsToFollow (5)
                                            .withStatusCode (&status));
}

bool parseEffectNames (const String& json, std::vector<String>& names)
{
    var root;
    if (JSON::parse (json, root).failed()) return false;
    const auto list = root.isArray() ? root : root["effects"];
    auto* array = list.getArray();
    if (array == nullptr) return false;

    names.clear();
    for (auto& item : *array)
    {
        const auto name = item.isString() ? item.toString() : item["name"].toString();
        if (name.isNotEmpty()) names.push_back (name);
    }
    return ! names.empty();
}

Result fetchEffects (Release& release, const Product& product)
{
    for (auto& asset : release.assets)
        if (asset.name == "effects.json")
        {
            if (! isTrustedUrl (asset.url, product)) return Result::fail ("Unexpected address for effects.json");
            int status = 0;
            auto stream = open (asset.url, status);
            if (stream == nullptr || status != 200) return Result::fail ("Cannot read effects.json");
            release.effectsKnown = parseEffectNames (stream->readEntireStreamAsString().substring (0, 1 << 20), release.effects);
            return release.effectsKnown ? Result::ok() : Result::fail ("effects.json is unreadable");
        }
    return Result::ok(); // none published: everything stays selectable
}

Result fetchReleases (const String& repo, std::vector<Release>& out)
{
    int status = 0;
    auto stream = open ("https://api.github.com/repos/asanielofficial/" + repo + "/releases?per_page=100", status);
    if (stream == nullptr) return Result::fail ("Cannot reach GitHub.");
    if (status == 403 || status == 429) return Result::fail ("GitHub refused the request (possibly the hourly limit).");
    if (status == 404) return Result::fail ("No release found.");
    if (status != 200) return Result::fail ("GitHub returned error " + String (status) + ".");

    String error;
    return parseReleases (stream->readEntireStreamAsString(), out, error) ? Result::ok() : Result::fail (error);
}

Result fetchLatestRelease (const String& repo, Release& out)
{
    int status = 0;
    auto stream = open ("https://api.github.com/repos/asanielofficial/" + repo + "/releases/latest", status);
    if (stream == nullptr) return Result::fail ("Cannot reach GitHub.");
    if (status == 403 || status == 429) return Result::fail ("GitHub refused the request (possibly the hourly limit).");
    if (status == 404) return Result::fail ("No release found.");
    if (status != 200) return Result::fail ("GitHub returned error " + String (status) + ".");

    String error;
    return parseRelease (stream->readEntireStreamAsString(), out, error) ? Result::ok() : Result::fail (error);
}

Result download (const Asset& asset, const Product& product, const File& destination, std::function<bool (double)> progress)
{
    if (! isTrustedUrl (asset.url, product)) return Result::fail ("Unexpected download address: " + asset.url);

    int status = 0;
    auto in = open (asset.url, status);
    if (in == nullptr || status != 200) return Result::fail ("Download failed for " + asset.name);

    destination.deleteFile();
    {
        FileOutputStream out (destination);
        if (! out.openedOk()) return Result::fail ("Cannot write the download to disk.");

        HeapBlock<char> buffer (65536);
        int64 total = 0;
        while (! in->isExhausted())
        {
            const int n = in->read (buffer, 65536);
            if (n <= 0) break;
            if (! out.write (buffer, (size_t) n)) return Result::fail ("The disk may be full.");
            total += n;
            if (! progress (asset.size > 0 ? (double) total / (double) asset.size : -1.0))
                return Result::fail ("Cancelled.");
        }
    }

    if (asset.size > 0 && destination.getSize() != asset.size) return Result::fail ("The download was incomplete.");
    if (asset.sha256.isNotEmpty() && SHA256 (destination).toHexString() != asset.sha256)
        return Result::fail ("Checksum mismatch for " + asset.name);
    return Result::ok();
}
}
