#include "Library.h"
#include "Core.h"

using namespace juce;

namespace vial {

const char* const presetCatalogUrl = "https://raw.githubusercontent.com/asanielofficial/VialEffects/main/presets.json";

static const char* const backupMarker = "vial-backup.json";
static constexpr int64 maxUnpacked = (int64) 4 * 1024 * 1024 * 1024;
static constexpr int maxEntries = 50000;

String kindName (Kind k)
{
    switch (k)
    {
        case Kind::preset:    return "Preset";
        case Kind::wavetable: return "Wavetable";
        case Kind::sample:    return "Sample";
        case Kind::lfo:       return "LFO";
        case Kind::warp:      return "Warp shape";
        case Kind::skin:      return "Skin";
    }
    return {};
}

String hostName (Host h) { return h == Host::synth ? "VialSynth" : "VialFX"; }

static String kindFolder (Kind k)
{
    switch (k)
    {
        case Kind::preset:    return "Presets";
        case Kind::wavetable: return "Wavetables";
        case Kind::sample:    return "Samples";
        case Kind::lfo:       return "LFOs";
        case Kind::warp:      return "Spectral Shapes";
        case Kind::skin:      return "Skins";
    }
    return {};
}

//==============================================================================
static File defaultDataFolder (Host host)
{
    const auto home = File::getSpecialLocation (File::userHomeDirectory);
    const String name = host == Host::synth ? "VialSynth" : "vialfx";
    switch (currentOs())
    {
        case Os::windows: return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile (name);
        case Os::mac:     return home.getChildFile ("Music").getChildFile (name);
        case Os::linux_:  break;
    }
    const auto xdg = SystemStats::getEnvironmentVariable ("XDG_DATA_HOME", {}).trim();
    const auto base = xdg.isNotEmpty() ? File (xdg) : home.getChildFile (".local/share");
    return base.getChildFile (name.toLowerCase());
}

// The folder a plugin was told to use, from its settings file ("" when it has none).
static String configuredFolder (Host host)
{
    const String app = host == Host::synth ? "VialSynth" : "VialFX";
    // The settings folder is named after the program that wrote it: the plugin, the app or the effects build.
    for (auto& folder : StringArray { "vial", app.toLowerCase() })
    {
        File config;
        const auto home = File::getSpecialLocation (File::userHomeDirectory);
        if (currentOs() == Os::linux_)    config = home.getChildFile ("." + folder);
        else if (currentOs() == Os::mac)  config = home.getChildFile ("Library/Application Support").getChildFile (folder);
        else                              config = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile (folder);

        var json;
        if (JSON::parse (config.getChildFile (app + ".config").loadFileAsString(), json).wasOk())
        {
            const auto path = json["data_directory"].toString();
            if (File::isAbsolutePath (path) && File (path).isDirectory()) return path;
        }
    }
    return {};
}

Folders dataFolders()
{
    auto pick = [] (Host h)
    {
        const auto set = configuredFolder (h);
        return set.isNotEmpty() ? File (set) : defaultDataFolder (h);
    };
    return { pick (Host::synth), pick (Host::fx) };
}

//==============================================================================
String safePackName (const String& name)
{
    auto s = File::createLegalFileName (name).trim().trimCharactersAtStart (".").trimCharactersAtEnd (". ");
    // "User" is the plugins' own folder for what you save yourself.
    if (s.isEmpty() || s.equalsIgnoreCase ("User")) s = "Imported";
    return s.substring (0, 60).trim();
}

bool classify (const String& path, const Array<Host>& shared, Placement& out)
{
    auto parts = StringArray::fromTokens (path.replaceCharacter ('\\', '/'), "/", "");
    parts.removeEmptyStrings();
    if (parts.isEmpty() || parts.contains ("..") || parts.contains ("__MACOSX")) return false;
    const auto file = parts[parts.size() - 1];
    if (file.startsWithChar ('.')) return false;
    const auto ext = file.fromLastOccurrenceOf (".", false, false).toLowerCase();

    auto folderAt = [&parts] (const String& folder)
    {
        for (int i = parts.size() - 2; i >= 0; --i)
            if (parts[i].equalsIgnoreCase (folder)) return i;
        return -1;
    };

    out.hosts = shared;
    if (ext == "vialfx")                               { out.kind = Kind::preset; out.hosts = { Host::fx }; }
    else if (ext == "vialsynth" || ext == "vital")     { out.kind = Kind::preset; out.hosts = { Host::synth }; }
    else if (ext == "vitaltable")                        out.kind = Kind::wavetable;
    else if (ext == "wav" || ext == "flac")              out.kind = folderAt ("Wavetables") >= 0 ? Kind::wavetable : Kind::sample;
    else if (ext == "vialshape" || ext == "vitallfo")    out.kind = folderAt ("Spectral Shapes") >= 0 ? Kind::warp : Kind::lfo;
    else if (ext == "vialskin" || ext == "vitalskin")    out.kind = Kind::skin;
    else return false;

    // Keep the folders below "Presets", "Wavetables" and so on; anything above them is the pack's own layout.
    const int anchor = folderAt (kindFolder (out.kind));
    StringArray rest;
    for (int i = anchor >= 0 ? anchor + 1 : parts.size() - 1; i < parts.size(); ++i)
        rest.add (File::createLegalFileName (parts[i]));
    out.subPath = rest.joinIntoString ("/");

    if (out.kind == Kind::warp)   // the plugins read these from three fixed folders
    {
        String group = "Filter";
        for (auto& g : StringArray { "Filter", "Phaser", "Flanger" })
            if (folderAt (g) >= 0) group = g;
        out.subPath = group + "/" + File::createLegalFileName (file);
    }
    return true;
}

static String hashOf (const File& f) { return SHA256 (f).toHexString(); }

static File targetFor (const Folders& dirs, Host host, const Placement& p, const String& pack)
{
    const auto root = dirs.get (host);
    if (p.kind == Kind::warp)
        return root.getChildFile ("User").getChildFile (kindFolder (p.kind)).getChildFile (p.subPath);
    return root.getChildFile (pack).getChildFile (kindFolder (p.kind)).getChildFile (p.subPath);
}

static File freeName (const File& f)
{
    if (! f.exists()) return f;
    for (int i = 2;; ++i)
    {
        const auto next = f.getSiblingFile (f.getFileNameWithoutExtension() + " " + String (i) + f.getFileExtension());
        if (! next.exists()) return next;
    }
}

//==============================================================================
Library::Library (Folders f, File record) : dirs (std::move (f)), recordFile (std::move (record))
{
    if (! recordFile.existsAsFile()) return;
    var root;
    if (JSON::parse (recordFile.loadFileAsString(), root).failed() || ! root.isArray()) { readable = false; return; }
    for (auto& v : *root.getArray())
    {
        PackRecord r { v["name"].toString(), v["source"].toString(), v["version"].toString(), v["id"].toString(), {} };
        if (auto* files = v["files"].getArray())
            for (auto& item : *files)
                if (File::isAbsolutePath (item["path"].toString()))
                    r.files.push_back ({ File (item["path"].toString()), item["sha256"].toString() });
        records.push_back (std::move (r));
    }
}

bool Library::save() const
{
    if (! readable) return false;
    Array<var> list;
    for (auto& r : records)
    {
        Array<var> files;
        for (auto& f : r.files)
        {
            auto* o = new DynamicObject();
            o->setProperty ("path", f.file.getFullPathName());
            o->setProperty ("sha256", f.sha256);
            files.add (var (o));
        }
        auto* o = new DynamicObject();
        o->setProperty ("name", r.name);
        o->setProperty ("source", r.source);
        o->setProperty ("version", r.version);
        o->setProperty ("id", r.catalogId);
        o->setProperty ("files", files);
        list.add (var (o));
    }
    return recordFile.getParentDirectory().createDirectory().wasOk() && recordFile.replaceWithText (JSON::toString (var (list)));
}

File Library::hostRoot (const File& f) const
{
    return f.isAChildOf (dirs.synth) ? dirs.synth : f.isAChildOf (dirs.fx) ? dirs.fx : File();
}

static void removeEmptyFolders (File folder, const File& stopAt)
{
    while (folder.isAChildOf (stopAt) && folder.isDirectory()
             && folder.getNumberOfChildFiles (File::findFilesAndDirectories) == 0)
    {
        folder.deleteFile();
        folder = folder.getParentDirectory();
    }
}

String Library::Report::summary() const
{
    auto s = String (added) + (added == 1 ? " file" : " files") + " added";
    if (pack.isNotEmpty()) s << " to \"" << pack << "\"";
    if (same > 0)    s << ", " << same << " already there";
    if (renamed > 0) s << ", " << renamed << " renamed to keep yours";
    if (skipped > 0) s << ", " << skipped << " not Vial content";
    return s + ".";
}

Result Library::install (const File& source, String packName, const Array<Host>& shared, Report& report,
                         const String& catalogId, const String& version, const String& sourceText)
{
    if (! readable) return Result::fail ("library.json is damaged. Fix or delete it first.");
    if (! source.exists()) return Result::fail ("Cannot find " + source.getFullPathName());

    const auto temp = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallibrary", "");
    struct Cleanup { File f; ~Cleanup() { f.deleteRecursively(); } } cleanup { temp };

    const bool archive = source.hasFileExtension ("zip;vitalbank");
    File root = source;
    if (archive)
    {
        ZipFile zip (source);
        int64 total = 0;
        for (int i = 0; i < zip.getNumEntries(); ++i) total += zip.getEntry (i)->uncompressedSize;
        if (zip.getNumEntries() > maxEntries || total > maxUnpacked) return Result::fail ("The archive is too large.");
        const auto result = extractArchive (source, temp);
        if (result.failed()) return result;
        root = temp;
        if (root.getChildFile (backupMarker).existsAsFile()) return restore (root, report);
    }

    if (packName.isEmpty())
        packName = archive || source.isDirectory() ? source.getFileNameWithoutExtension() : String ("Imported");
    packName = safePackName (packName);
    report.pack = packName;

    Array<File> files;
    if (root.isDirectory()) files = root.findChildFiles (File::findFiles, true, "*", File::FollowSymlinks::no);
    else files.add (root);
    files.sort();
    if (files.size() > maxEntries) return Result::fail ("That folder holds too many files.");

    auto record = std::find_if (records.begin(), records.end(), [&] (const PackRecord& r) { return r.name == packName; });
    PackRecord updated = record != records.end() ? *record : PackRecord { packName, {}, {}, {}, {} };
    updated.source = sourceText.isNotEmpty() ? sourceText : source.getFullPathName();
    if (version.isNotEmpty()) updated.version = version;
    if (catalogId.isNotEmpty()) updated.catalogId = catalogId;

    Result result = Result::ok();
    for (auto& f : files)
    {
        const auto relative = root.isDirectory() ? f.getRelativePathFrom (root) : f.getFileName();
        Placement place;
        // Inside a folder or archive, the folder names say what a file is; a single file is judged by its parent too.
        const auto judged = root.isDirectory() ? relative : f.getParentDirectory().getFileName() + "/" + f.getFileName();
        if (! classify (judged, shared, place)) { ++report.skipped; continue; }
        const auto hash = hashOf (f);
        for (auto host : place.hosts)
        {
            auto target = targetFor (dirs, host, place, packName);
            if (target.existsAsFile())
            {
                if (hashOf (target) == hash) { ++report.same; continue; }
                target = freeName (target);
                ++report.renamed;
            }
            if (target.getParentDirectory().createDirectory().failed() || ! f.copyFileTo (target))
            {
                result = Result::fail ("Cannot write " + target.getFullPathName());
                break;
            }
            updated.files.push_back ({ target, hash });
            ++report.added;
        }
        if (result.failed()) break;
    }

    if (! updated.files.empty())   // recorded even after a failure, so it can be removed again
    {
        if (record != records.end()) *record = updated;
        else records.push_back (updated);
        if (! save() && result.wasOk()) result = Result::fail ("Cannot save library.json.");
    }
    if (result.wasOk() && report.added == 0 && report.same == 0)
        return Result::fail ("No presets or other Vial content found there.");
    return result;
}

Result Library::restore (const File& root, Report& report)
{
    for (auto host : { Host::synth, Host::fx })
    {
        const auto from = root.getChildFile (hostName (host));
        if (! from.isDirectory()) continue;
        for (auto& f : from.findChildFiles (File::findFiles, true))
        {
            Placement place;
            const auto relative = f.getRelativePathFrom (from);
            if (! classify (relative, { host }, place)) { ++report.skipped; continue; }
            const auto target = dirs.get (host).getChildFile (relative);
            if (target.existsAsFile()) { ++report.same; continue; }   // never overwritten
            if (target.getParentDirectory().createDirectory().failed() || ! f.copyFileTo (target))
                return Result::fail ("Cannot write " + target.getFullPathName());
            ++report.added;
        }
    }
    return Result::ok();
}

std::vector<Entry> Library::scan() const
{
    std::vector<Entry> out;
    for (auto host : { Host::synth, Host::fx })
    {
        const auto root = dirs.get (host);
        if (host == Host::fx && root == dirs.synth) continue;
        for (auto& packDir : root.findChildFiles (File::findDirectories, false))
            for (auto kind : { Kind::preset, Kind::wavetable, Kind::sample, Kind::lfo, Kind::warp, Kind::skin })
            {
                const auto folder = packDir.getChildFile (kindFolder (kind));
                if (! folder.isDirectory()) continue;
                for (auto& f : folder.findChildFiles (File::findFiles, true, "*", File::FollowSymlinks::no))
                {
                    Placement place;
                    if (! classify (kindFolder (kind) + "/" + f.getRelativePathFrom (folder), { host }, place)) continue;
                    Entry e { f, place.kind, host, f.getFileNameWithoutExtension(), packDir.getFileName(), {}, {} };
                    if (e.kind == Kind::preset && f.getSize() < 64 * 1024 * 1024)
                    {
                        const auto json = JSON::parse (f.loadFileAsString());
                        e.author = json["author"].toString();
                        e.style = json["preset_style"].toString();
                    }
                    out.push_back (std::move (e));
                }
            }
    }
    return out;
}

Result Library::removePack (const String& name, int& kept)
{
    kept = 0;
    const auto record = std::find_if (records.begin(), records.end(), [&] (const PackRecord& r) { return r.name == name; });
    if (record == records.end()) return Result::fail ("VialLauncher did not install \"" + name + "\".");
    for (auto& f : record->files)
    {
        if (! f.file.existsAsFile()) continue;
        const auto root = hostRoot (f.file);
        if (root == File() || hashOf (f.file) != f.sha256) { ++kept; continue; }
        if (! f.file.deleteFile()) return Result::fail ("Cannot delete " + f.file.getFullPathName());
        removeEmptyFolders (f.file.getParentDirectory(), root);
    }
    records.erase (record);
    return save() ? Result::ok() : Result::fail ("Cannot save library.json.");
}

void Library::fileMoved (const File& from, const File& to)
{
    for (auto& r : records)
        for (auto& f : r.files)
            if (f.file == from) f.file = to;
}

Result Library::moveToPack (const std::vector<Entry>& entries, const String& pack)
{
    const auto name = pack.equalsIgnoreCase ("User") ? String ("User") : safePackName (pack);
    for (auto& e : entries)
    {
        if (e.pack == name) continue;
        const auto root = dirs.get (e.host);
        const auto below = e.file.getRelativePathFrom (root.getChildFile (e.pack));
        const auto target = freeName (root.getChildFile (name).getChildFile (below));
        if (target.getParentDirectory().createDirectory().failed() || ! e.file.moveFileTo (target))
            return Result::fail ("Cannot move " + e.file.getFileName());
        fileMoved (e.file, target);
        removeEmptyFolders (e.file.getParentDirectory(), root);
    }
    save();
    return Result::ok();
}

Result Library::rename (const Entry& e, const String& newName)
{
    const auto clean = File::createLegalFileName (newName).trim().trimCharactersAtStart (".");
    if (clean.isEmpty()) return Result::fail ("That name cannot be used.");
    const auto target = e.file.getSiblingFile (clean + e.file.getFileExtension());
    if (target == e.file) return Result::ok();
    if (target.exists()) return Result::fail ("There is already a file with that name.");
    if (! e.file.moveFileTo (target)) return Result::fail ("Cannot rename " + e.file.getFileName());
    fileMoved (e.file, target);
    save();
    return Result::ok();
}

Result Library::remove (const std::vector<Entry>& entries)
{
    for (auto& e : entries)
    {
        const auto root = dirs.get (e.host);
        if (! e.file.isAChildOf (root)) continue;
        if (! e.file.moveToTrash() && ! e.file.deleteFile()) return Result::fail ("Cannot delete " + e.file.getFileName());
        removeEmptyFolders (e.file.getParentDirectory(), root);
        for (auto& r : records)
            r.files.erase (std::remove_if (r.files.begin(), r.files.end(),
                                           [&] (const PackRecord::File& f) { return f.file == e.file; }), r.files.end());
    }
    records.erase (std::remove_if (records.begin(), records.end(), [] (const PackRecord& r) { return r.files.empty(); }),
                   records.end());
    save();
    return Result::ok();
}

std::vector<Entry> Library::duplicates (const std::vector<Entry>& entries)
{
    std::set<String> seen;
    std::vector<Entry> out;
    for (auto& e : entries)
        if (! seen.insert (hostName (e.host) + "|" + String ((int) e.kind) + "|" + hashOf (e.file)).second)
            out.push_back (e);
    return out;
}

static Result writeZip (ZipFile::Builder& zip, const File& target)
{
    TemporaryFile temp (target);
    {
        FileOutputStream out (temp.getFile());
        if (! out.openedOk() || ! zip.writeToStream (out, nullptr)) return Result::fail ("Cannot write " + target.getFullPathName());
    }
    return temp.overwriteTargetFileWithTemporary() ? Result::ok() : Result::fail ("Cannot write " + target.getFullPathName());
}

Result Library::exportBank (const std::vector<Entry>& entries, const File& target) const
{
    ZipFile::Builder zip;
    StringArray names;
    for (auto& e : entries)
    {
        const auto inPack = e.file.getRelativePathFrom (dirs.get (e.host).getChildFile (e.pack)).replaceCharacter ('\\', '/');
        const auto pack = e.pack == "User" ? target.getFileNameWithoutExtension() : e.pack;
        const auto name = safePackName (pack) + "/" + inPack;
        if (names.contains (name, true)) continue;   // the same content, listed for both plugins
        names.add (name);
        zip.addFile (e.file, 9, name);
    }
    return names.isEmpty() ? Result::fail ("Nothing to export.") : writeZip (zip, target);
}

Result Library::backup (const File& target) const
{
    ZipFile::Builder zip;
    int count = 0;
    for (auto& e : scan())
    {
        zip.addFile (e.file, 6, hostName (e.host) + "/"
                                    + e.file.getRelativePathFrom (dirs.get (e.host)).replaceCharacter ('\\', '/'));
        ++count;
    }
    if (count == 0) return Result::fail ("There is nothing to back up yet.");
    zip.addEntry (new MemoryInputStream ("{}", 2, true), 9, backupMarker, Time::getCurrentTime());
    return writeZip (zip, target);
}

//==============================================================================
bool parsePresetCatalog (const String& json, std::vector<CatalogPack>& out)
{
    var root;
    if (JSON::parse (json, root).failed()) return false;
    auto* list = root["packs"].getArray();
    if (list == nullptr) return false;
    out.clear();
    for (auto& v : *list)
    {
        CatalogPack p { v["id"].toString(), v["name"].toString(), v["author"].toString(), v["description"].toString(),
                        v["version"].toString(), v["url"].toString(), v["sha256"].toString().toLowerCase() };
        if (p.id.isNotEmpty() && p.name.isNotEmpty() && checkLink (p.url).wasOk())
            out.push_back (std::move (p));
    }
    return true;
}

Result checkLink (const String& url)
{
    if (! url.startsWithIgnoreCase ("https://") || url.containsAnyOf (" \t\r\n"))
        return Result::fail ("Only https links can be used.");
    const auto host = url.substring (8).upToFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false)
                         .fromLastOccurrenceOf ("@", false, false).upToFirstOccurrenceOf (":", false, false)
                         .trimCharactersAtEnd (".").toLowerCase();
    // The source's licence does not allow builds made from it to use these sites.
    const String blocked = String ("vital") + ".audio";
    if (host == blocked || host.endsWith ("." + blocked))
        return Result::fail ("VialLauncher does not download from that site. Get the files in your browser and add them.");
    return host.containsChar ('.') ? Result::ok() : Result::fail ("That is not a web address.");
}

String downloadAddress (const String& url, String& fileName)
{
    const auto clean = url.upToFirstOccurrenceOf ("?", false, false).upToFirstOccurrenceOf ("#", false, false)
                          .trimCharactersAtEnd ("/");
    if (clean.startsWithIgnoreCase ("https://github.com/"))
    {
        auto parts = StringArray::fromTokens (clean.substring (19), "/", "");
        if (parts.size() == 2)
        {
            const auto repo = parts[1].endsWith (".git") ? parts[1].dropLastCharacters (4) : parts[1];
            fileName = File::createLegalFileName (repo) + ".zip";
            return "https://github.com/" + parts[0] + "/" + repo + "/archive/HEAD.zip";   // the default branch
        }
    }
    fileName = File::createLegalFileName (URL::removeEscapeChars (clean.fromLastOccurrenceOf ("/", false, false)));
    return url;
}

static Result fetchStream (String address, std::unique_ptr<InputStream>& in)
{
    // Redirects are followed by hand so that every address on the way is checked.
    for (int hop = 0; hop < 8; ++hop)
    {
        const auto ok = checkLink (address);
        if (ok.failed()) return ok;
        int status = 0;
        StringPairArray headers;
        in = URL (address).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                                  .withExtraHeaders ("User-Agent: VialLauncher")
                                                  .withConnectionTimeoutMs (20000)
                                                  .withNumRedirectsToFollow (0)
                                                  .withResponseHeaders (&headers)
                                                  .withStatusCode (&status));
        if (in != nullptr && status >= 300 && status < 400)
        {
            const auto next = headers.getValue ("Location", {});
            if (next.isEmpty()) break;
            address = next.startsWithChar ('/') ? address.substring (0, address.indexOfChar (8, '/')) + next : next;
            continue;
        }
        if (in == nullptr || status != 200)
            return Result::fail ("The download failed" + (status > 0 ? " (HTTP " + String (status) + ")." : String (".")));
        return Result::ok();
    }
    return Result::fail ("The link redirects too often.");
}

Result downloadLink (const String& url, const File& folder, File& downloaded, const String& sha256)
{
    String name;
    const auto address = downloadAddress (url, name);
    Placement ignored;
    const bool archive = name.endsWithIgnoreCase (".zip") || name.endsWithIgnoreCase (".vitalbank");
    if (! archive && ! classify (name, { Host::synth }, ignored))
        return Result::fail ("The link must end in a zip, a bank or a preset file, or be a GitHub repository.");

    std::unique_ptr<InputStream> in;
    const auto opened = fetchStream (address, in);
    if (opened.failed()) return opened;

    folder.createDirectory();
    downloaded = folder.getChildFile (name);
    {
        FileOutputStream out (downloaded);
        if (! out.openedOk()) return Result::fail ("Cannot write the download to disk.");
        if (out.writeFromInputStream (*in, maxUnpacked) <= 0) return Result::fail ("The download was empty.");
    }
    if (sha256.isNotEmpty() && SHA256 (downloaded).toHexString() != sha256)
        return Result::fail ("Checksum mismatch: the file is not the one the catalog lists.");
    return Result::ok();
}

Result fetchPresetCatalog (std::vector<CatalogPack>& out)
{
    out.clear();
    int status = 0;
    auto in = URL (presetCatalogUrl).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                                            .withExtraHeaders ("User-Agent: VialLauncher")
                                                            .withConnectionTimeoutMs (20000)
                                                            .withStatusCode (&status));
    if (status == 404) return Result::ok();   // no catalog yet
    if (in == nullptr || status != 200) return Result::fail ("Could not reach the catalog.");
    return parsePresetCatalog (in->readEntireStreamAsString(), out) ? Result::ok()
                                                                    : Result::fail ("The catalog is unreadable.");
}
}
