#include "../src/Core.h"
#include "../src/Library.h"

using namespace juce;
using namespace vial;

static int failures = 0;
#define CHECK(x) do { if (! (x)) { ++failures; std::cout << "FAIL line " << __LINE__ << ": " #x << std::endl; } } while (false)

static void makeZip (const File& zipFile, const File& source, const String& storedName)
{
    ZipFile::Builder builder;
    builder.addFile (source, 6, storedName);
    zipFile.deleteFile();
    FileOutputStream out (zipFile);
    builder.writeToStream (out, nullptr);
}

int main()
{
    const auto root = File::getSpecialLocation (File::tempDirectory).getNonexistentChildFile ("viallauncher-test", "");
    root.createDirectory();
    const auto& synth  = catalog()[0];
    const auto& fx     = catalog()[1];
    const auto& bundle = catalog()[2];

    Release r;
    String error;
    CHECK (parseRelease (R"({"tag_name":"v1.3","assets":[
        {"name":"VialFX-Bundle-1.3-Setup-windows.exe","size":1},
        {"name":"VialFX-Bundle-1.3-windows.zip","size":2,"digest":"sha256:ABC"},
        {"name":"VialFX-Bundle-1.3-linux.tar.gz","size":3}]})", r, error));
    CHECK (r.version == "1.3");
    CHECK (findAsset (r, bundle, Os::windows, "clap")->name == "VialFX-Bundle-1.3-windows.zip");
    CHECK (findAsset (r, bundle, Os::windows, "vst3")->sha256 == "abc");
    CHECK (findAsset (r, bundle, Os::linux_, "vst3")->name == "VialFX-Bundle-1.3-linux.tar.gz");
    CHECK (findAsset (r, bundle, Os::mac, "vst3") == nullptr);
    CHECK (! parseRelease ("{\"message\":\"Not Found\"}", r, error) && error == "Not Found");
    CHECK (! parseRelease ("<html>", r, error));

    // Release lists: stable newest first, the nightly last, drafts ignored
    std::vector<Release> list;
    CHECK (parseReleases (R"([
        {"tag_name":"nightly","prerelease":true,"published_at":"2026-12-10T01:02:03Z","assets":[
            {"name":"VialSynth-nightly-20261210-abc1234-windows-vst3.zip","size":1},
            {"name":"VialFX-Bundle-1.4.1-windows.zip","size":2},
            {"name":"VialFX-Bundle-1.4.1-linux.tar.gz","size":3}]},
        {"tag_name":"v1.3","prerelease":false,"assets":[]},
        {"tag_name":"v1.10","prerelease":false,"assets":[]},
        {"tag_name":"v1.9","draft":true,"assets":[]},
        {"tag_name":"v1.2","prerelease":false,"assets":[]}])", list, error));
    CHECK (list.size() == 4);
    CHECK (list[0].version == "1.10" && list[1].version == "1.3" && list[2].version == "1.2");
    CHECK (list[3].nightly && list[3].version == "nightly-2026-12-10");
    CHECK (findAsset (list[3], synth, Os::windows, "vst3")->name == "VialSynth-nightly-20261210-abc1234-windows-vst3.zip");
    CHECK (findAsset (list[3], synth, Os::windows, "clap") == nullptr);
    CHECK (findAsset (list[3], bundle, Os::windows, "vst3")->name == "VialFX-Bundle-1.4.1-windows.zip");
    CHECK (findAsset (list[3], bundle, Os::linux_, "vst3")->name == "VialFX-Bundle-1.4.1-linux.tar.gz");
    CHECK (findAsset (list[3], fx, Os::windows, "vst3") == nullptr);
    CHECK (parseReleases (R"({"tag_name":"v1.2","assets":[]})", list, error) && list.size() == 1);
    CHECK (! parseReleases ("[]", list, error));

    std::vector<String> names;
    CHECK (parseEffectNames (R"({"effects":[{"name":"Vial Chorus"},{"name":"Vial Ultracomb"}]})", names) && names.size() == 2);
    CHECK (parseEffectNames (R"(["Vial Delay"])", names) && names.size() == 1 && names[0] == "Vial Delay");
    CHECK (! parseEffectNames ("{}", names) && ! parseEffectNames ("nonsense", names));

    Release f { "1.5", { { "VialFX-1.5-macos-au.zip", {}, {}, 0 } } };
    CHECK (findAsset (f, fx, Os::mac, "component") != nullptr);
    CHECK (findAsset (f, fx, Os::mac, "vst3") == nullptr);

    CHECK (synth.formats (Os::windows) == StringArray ({ "vst3", "clap", "standalone" }));
    CHECK (synth.formats (Os::linux_).contains ("lv2"));
    CHECK (fx.formats (Os::windows).contains ("lv2") && ! fx.formats (Os::windows).contains ("component"));
    CHECK (bundle.formats (Os::mac) == StringArray ({ "vst3", "clap", "component", "lv2" }));
    CHECK (itemFileName ("VialSynth", "standalone", Os::windows) == "VialSynth.exe");
    CHECK (itemFileName ("VialSynth", "standalone", Os::mac) == "VialSynth.app");
    CHECK (itemFileName ("VialSynth", "standalone", Os::linux_) == "VialSynth");
    Release s { "1.3.1", { { "VialSynth-1.3.1-windows-standalone.zip", {}, {}, 0 } } };
    CHECK (findAsset (s, synth, Os::windows, "standalone") != nullptr);

    CHECK (isNewerVersion ("0.3", "0.2.0"));
    CHECK (isNewerVersion ("v0.10.0", "0.9.9"));
    CHECK (! isNewerVersion ("0.2", "0.2.0"));
    CHECK (! isNewerVersion ("0.1.9", "0.2.0"));
    CHECK (! isNewerVersion ("", "0.2.0"));

    CHECK (isTrustedUrl ("https://github.com/asanielofficial/vialsynth/releases/download/v1.2/a.zip", synth));
    CHECK (! isTrustedUrl ("https://example.com/a.zip", synth));
    CHECK (! isTrustedUrl ("http://github.com/asanielofficial/vialsynth/releases/download/v1/a.zip", synth));

    // zip -> extract -> find -> install -> update -> uninstall
    const auto source = root.getChildFile ("plugin.bin");
    source.replaceWithText ("v1");
    const auto zip = root.getChildFile ("a.zip");
    makeZip (zip, source, "VialFX-Bundle/VST3/Vial Delay.vst3/Contents/lib.so");
    CHECK (extractArchive (zip, root.getChildFile ("x")).wasOk());
    const auto found = findItem (root.getChildFile ("x"), "Vial Delay.vst3");
    CHECK (found.isDirectory());

    const auto target = root.getChildFile ("plugins/Vial Delay.vst3");
    CHECK (replaceItem (found, target).wasOk());
    found.getChildFile ("Contents/lib.so").replaceWithText ("v2");
    CHECK (replaceItem (found, target).wasOk());
    CHECK (target.getChildFile ("Contents/lib.so").loadFileAsString() == "v2");
    CHECK (! target.getSiblingFile ("Vial Delay.vst3.old").exists());
    CHECK (replaceItem (root.getChildFile ("missing"), target).failed() && target.exists());

    // tar.gz, as used by the Linux bundle
    const auto tarball = root.getChildFile ("a.tar.gz");
    ChildProcess tar;
    CHECK (tar.start (StringArray { "tar", "-czf", tarball.getFullPathName(), "-C", root.getChildFile ("x").getFullPathName(), "VialFX-Bundle" }));
    tar.waitForProcessToFinish (30000);
    CHECK (extractArchive (tarball, root.getChildFile ("t")).wasOk());
    CHECK (findItem (root.getChildFile ("t"), "Vial Delay.vst3").exists());

    // a path that climbs out of the folder is refused
    makeZip (zip, source, "../escape.txt");
    CHECK (extractArchive (zip, root.getChildFile ("y")).failed());
    CHECK (! root.getChildFile ("escape.txt").exists());

    const auto record = root.getChildFile ("installed.json");
    {
        Manifest m (record);
        CHECK (m.put ({ "bundle", "Vial Delay", "vst3", "1.3", target }));
    }
    {
        Manifest m (record);
        CHECK (m.find ("bundle", "Vial Delay", "vst3") != nullptr);
    }

    // removal, and the guard against touching anything that is not a plugin
    CHECK (applyOp ({ {}, target, {} }).wasOk() && ! target.exists());
    CHECK (applyOp ({ {}, root.getChildFile ("x"), {} }).failed() && root.getChildFile ("x").exists());
    CHECK (applyOp ({ source, root.getChildFile ("plugins/Vial EQ.vst3"), {} }).failed()); // name mismatch

    // moving: install in the new place, then remove the old copy, through a plan as the admin helper does
    const auto built = root.getChildFile ("x/VialFX-Bundle/VST3/Vial Delay.vst3");
    const auto oldCopy = root.getChildFile ("old/Vial Delay.vst3");
    const auto newCopy = root.getChildFile ("new/Vial Delay.vst3");
    CHECK (applyOp ({ built, oldCopy, {} }).wasOk());
    const auto plan = root.getChildFile ("plan.json");
    CHECK (writePlan (plan, { { built, newCopy, {} }, { {}, oldCopy, newCopy } }));
    CHECK (runPlan (plan) == 2);
    CHECK (newCopy.exists() && ! oldCopy.exists());

    // the same file reached twice is never deleted
    CHECK (applyOp ({ {}, newCopy, newCopy }).wasOk() && newCopy.exists());

    // a failed install stops the plan before the old copy is removed
    CHECK (writePlan (plan, { { root.getChildFile ("gone/Vial Delay.vst3"), oldCopy, {} }, { {}, newCopy, oldCopy } }));
    CHECK (runPlan (plan) == 0 && newCopy.exists());
    plan.replaceWithText (R"([{"source":"relative","target":")" + newCopy.getFullPathName().replace ("\\", "\\\\") + R"("}])");
    CHECK (runPlan (plan) == 0 && newCopy.exists());

    CHECK (canWriteIn (root.getChildFile ("not/yet/there")));
    CHECK (! root.getChildFile ("not").exists());
    for (auto& format : { "vst3", "clap", "lv2", "standalone" })
        CHECK (systemPluginFolder (format) != userPluginFolder (format));

    record.replaceWithText ("not json");
    Manifest broken (record);
    CHECK (! broken.isReadable() && ! broken.put ({ "a", "b", "vst3", "1", target }));
    CHECK (record.loadFileAsString() == "not json");


    // ---- effect packs
    std::vector<Product> packs;
    CHECK (parsePackCatalog (R"({"packs":[
        {"id":"ultracomb","name":"Ultracomb","repo":"VialEffects","tag_prefix":"ultracomb-","description":"Comb","hosts":["vialfx"]},
        {"id":"../evil","name":"x","repo":"VialEffects"},
        {"id":"ok","repo":"bad/repo"},
        {"id":"solo","name":"Solo","repo":"VialSolo"}]})", packs, error));
    CHECK (packs.size() == 2 && packs[0].pack && packs[0].id == "pack-ultracomb" && packs[0].plugins[0] == "ultracomb");
    CHECK (packs[0].tagPrefix == "ultracomb-" && packs[1].tagPrefix.isEmpty() && packs[1].name == "Solo");
    CHECK (packs[0].formats (Os::windows) == StringArray ({ "pack" }));
    CHECK (! parsePackCatalog ("nonsense", packs, error));
    const auto& uc = packs[0];

    CHECK (parseReleases (R"([
        {"tag_name":"fx-nightly","prerelease":true,"published_at":"2026-12-24T01:02:03Z","assets":[]},
        {"tag_name":"ultracomb-nightly","prerelease":true,"published_at":"2026-12-24T01:02:03Z","assets":[
            {"name":"ultracomb-0.9.0-windows-x64.zip","size":1,"browser_download_url":"https://github.com/asanielofficial/VialEffects/releases/download/ultracomb-nightly/ultracomb-0.9.0-windows-x64.zip"},
            {"name":"ultracomb-0.9.0-macos-universal.zip","size":1},{"name":"ultracomb-0.9.0-linux-x64.zip","size":1},
            {"name":"pack.json","size":1}]},
        {"tag_name":"ultracomb-v1.0.0","assets":[{"name":"ultracomb-1.0.0-linux-x64.zip","size":1}]},
        {"tag_name":"ultracomb-v0.9","assets":[]},
        {"tag_name":"other-v3.0","assets":[]}])", list, error, "ultracomb-"));
    CHECK (list.size() == 3 && list[0].version == "1.0.0" && list[1].version == "0.9" && list[2].nightly);
    CHECK (findAsset (list[0], uc, Os::linux_, "pack")->name == "ultracomb-1.0.0-linux-x64.zip");
    CHECK (findAsset (list[0], uc, Os::windows, "pack") == nullptr);
    CHECK (findAsset (list[2], uc, Os::windows, "pack")->name == "ultracomb-0.9.0-windows-x64.zip");   // a nightly: the pack's own version
    CHECK (findAsset (list[2], uc, Os::mac, "pack")->name == "ultracomb-0.9.0-macos-universal.zip");
    CHECK (isTrustedUrl (findAsset (list[2], uc, Os::windows, "pack")->url, uc));
    CHECK (! isTrustedUrl ("https://github.com/asanielofficial/vialsynth/releases/download/v1/a.zip", uc));
    CHECK (itemFileName ("ultracomb", "pack", Os::windows) == "ultracomb");
    CHECK (systemPluginFolder ("pack") != userPluginFolder ("pack") && userPluginFolder ("pack").getFileName().equalsIgnoreCase ("effects"));
    CHECK (systemPluginFolder ("pack").getFileName().equalsIgnoreCase ("effects"));

    // pack.json and the host version check
    Release rel;
    CHECK (parsePackInfo (R"({"id":"ultracomb","version":"1.0.0","format":1,"hosts":{"vialfx":"1.7","vialsynth":"1.4"}})", rel, uc));
    CHECK (rel.hostsKnown && rel.hosts["vialfx"] == "1.7");
    CHECK (! parsePackInfo (R"({"id":"other","hosts":{"vialfx":"1.7"}})", rel, uc));
    parsePackInfo (R"({"id":"ultracomb","hosts":{"vialfx":"1.7","vialsynth":"1.4"}})", rel, uc);
    const auto hostFile = root.getChildFile ("VialFX.vst3");
    hostFile.createDirectory();
    {
        Manifest none (root.getChildFile ("none.json"));
        CHECK (packBlocker (rel, none).isEmpty());                                     // no host installed: nothing to compare
        Manifest m (root.getChildFile ("hosts.json"));
        m.put ({ "vialfx", "VialFX", "vst3", "1.6", hostFile });
        CHECK (packBlocker (rel, m) == "Needs VialFX 1.7 or newer (you have 1.6).");
        m.put ({ "vialfx", "VialFX", "vst3", "1.7", hostFile });
        CHECK (packBlocker (rel, m).isEmpty());
        m.put ({ "vialfx", "VialFX", "vst3", "nightly-2026-12-20", hostFile });
        CHECK (packBlocker (rel, m).isEmpty());                                        // a nightly counts as new enough
        m.put ({ "vialfx", "VialFX", "vst3", "1.6", hostFile });
        m.put ({ "vialsynth", "VialSynth", "vst3", "1.4.1", hostFile });
        CHECK (packBlocker (rel, m).isEmpty());                                        // one host that can load it is enough
    }

    // a pack folder: validated, installed into an "effects" folder, removed again, and nothing else is touched
    const auto packSrc = root.getChildFile ("pk/ultracomb");
    packSrc.createDirectory();
    const String libName = currentOs() == Os::windows ? "ultracomb.dll" : currentOs() == Os::mac ? "ultracomb.dylib" : "ultracomb.so";
    packSrc.getChildFile ("effect.json").replaceWithText ("{\"id\":\"ultracomb\",\"format\":1,\"library\":{\"windows\":\"ultracomb.dll\",\"macos\":\"ultracomb.dylib\",\"linux\":\"ultracomb.so\"}}");
    CHECK (checkPackFolder (packSrc, "ultracomb", currentOs()).failed());              // no library yet
    packSrc.getChildFile (libName).replaceWithText ("lib");
    CHECK (checkPackFolder (packSrc, "ultracomb", currentOs()).wasOk());
    CHECK (checkPackFolder (packSrc, "other", currentOs()).failed());
    packSrc.getChildFile ("effect.json").replaceWithText ("{\"id\":\"ultracomb\",\"format\":2,\"library\":{\"linux\":\"ultracomb.so\"}}");
    CHECK (checkPackFolder (packSrc, "ultracomb", currentOs()).failed());
    packSrc.getChildFile ("effect.json").replaceWithText ("{\"id\":\"ultracomb\",\"format\":1,\"library\":{\"windows\":\"..\\\\x.dll\",\"macos\":\"../x\",\"linux\":\"../x\"}}");
    CHECK (checkPackFolder (packSrc, "ultracomb", currentOs()).failed());               // a library path may not climb out
    packSrc.getChildFile ("effect.json").replaceWithText ("{\"id\":\"ultracomb\",\"format\":1,\"library\":{\"windows\":\"ultracomb.dll\",\"macos\":\"ultracomb.dylib\",\"linux\":\"ultracomb.so\"}}");

    const auto effectsDir = root.getChildFile ("fx/Effects");
    CHECK (applyOp ({ packSrc, effectsDir.getChildFile ("ultracomb"), {} }).wasOk());
    CHECK (effectsDir.getChildFile ("ultracomb").getChildFile (libName).existsAsFile());
    CHECK (applyOp ({ packSrc, root.getChildFile ("fx/Other/ultracomb"), {} }).failed());           // not an effects folder
    CHECK (applyOp ({ packSrc, effectsDir.getChildFile ("Ultra Comb"), {} }).failed());             // not a pack id (and a name mismatch)
    CHECK (applyOp ({ {}, effectsDir, {} }).failed() && effectsDir.exists());                       // the folder itself is never removed
    CHECK (applyOp ({ {}, root.getChildFile ("fx/Other"), {} }).failed());
    CHECK (applyOp ({ {}, effectsDir.getChildFile ("ultracomb"), {} }).wasOk() && ! effectsDir.getChildFile ("ultracomb").exists());
    CHECK (effectsDir.exists());

    setPackProducts (packs);
    CHECK (catalog().size() == builtInProductCount() + 2 && catalog()[builtInProductCount()].pack);
    setPackProducts ({});
    CHECK (catalog().size() == builtInProductCount());

    // Against the published pack, when asked for (needs the network): VIAL_LIVE=1
    if (juce::SystemStats::getEnvironmentVariable ("VIAL_LIVE", {}) == "1")
    {
        std::vector<Product> livePacks;
        const auto cat = fetchPackCatalog (livePacks);
        std::cout << "live catalogue: " << (cat.wasOk() ? String (livePacks.size()) + " pack(s)" : cat.getErrorMessage()) << std::endl;
        if (! cat.wasOk())   // not published yet: the entry that will be in it
            parsePackCatalog (R"({"packs":[{"id":"ultracomb","name":"Ultracomb","repo":"VialEffects","tag_prefix":"ultracomb-"}]})", livePacks, error);
        if (! livePacks.empty())
        {
            const auto& pk = livePacks[0];
            std::vector<Release> rels;
            CHECK (fetchReleases (pk.repo, rels, pk.tagPrefix).wasOk() && ! rels.empty());
            auto& chosen = rels.back();   // the nightly, or the oldest stable
            CHECK (fetchPackInfo (chosen, pk).wasOk() && chosen.hostsKnown);
            const auto* asset = findAsset (chosen, pk, currentOs(), "pack");
            CHECK (asset != nullptr);
            if (asset != nullptr)
            {
                const auto zipFile = root.getChildFile ("live.zip");
                CHECK (download (*asset, pk, zipFile, [] (double) { return true; }).wasOk());
                CHECK (extractArchive (zipFile, root.getChildFile ("live")).wasOk());
                const auto folder = findItem (root.getChildFile ("live"), pk.plugins[0]);
                CHECK (folder.isDirectory() && checkPackFolder (folder, pk.plugins[0], currentOs()).wasOk());
                std::cout << "live pack: " << asset->name << ", hosts vialfx " << chosen.hosts["vialfx"] << std::endl;
            }
        }
    }

    // Presets and other content.
    {
        const auto lib = root.getChildFile ("library");
        const Folders dirs { lib.getChildFile ("synth"), lib.getChildFile ("fx") };
        const juce::Array<Host> both { Host::synth, Host::fx };
        Placement p;
        CHECK (classify ("Pack/Presets/Bass/One.vital", both, p) && p.hosts.size() == 1 && p.hosts[0] == Host::synth && p.subPath == "Bass/One.vital");
        CHECK (classify ("x.vialfx", both, p) && p.hosts[0] == Host::fx && p.kind == Kind::preset);
        CHECK (classify ("P/Wavetables/a.wav", both, p) && p.kind == Kind::wavetable && p.hosts.size() == 2);
        CHECK (classify ("a.wav", both, p) && p.kind == Kind::sample);
        CHECK (classify ("Spectral Shapes/Phaser/s.vialshape", both, p) && p.kind == Kind::warp && p.subPath == "Phaser/s.vialshape");
        CHECK (! classify ("../x.vital", both, p) && ! classify ("run.exe", both, p) && ! classify ("__MACOSX/a.wav", both, p));
        CHECK (safePackName ("User") == "Imported" && safePackName ("..") == "Imported" && ! safePackName ("a/b").containsChar ('/'));
        CHECK (checkLink ("https://example.org/a.zip").wasOk() && checkLink ("http://example.org/a.zip").failed());
        CHECK (checkLink (juce::String ("https://store.vital") + ".audio/a.zip").failed());
        CHECK (checkLink (juce::String ("https://me@vital") + ".audio./a.zip").failed());
        juce::String name;
        CHECK (downloadAddress ("https://github.com/o/r", name) == "https://github.com/o/r/archive/HEAD.zip" && name == "r.zip");

        const auto source = lib.getChildFile ("Cool Pack");
        source.getChildFile ("Presets").createDirectory();
        source.getChildFile ("Presets/A.vital").replaceWithText (R"({"author":"me","preset_style":"Bass"})");
        source.getChildFile ("Presets/B.vialfx").replaceWithText ("{}");
        source.getChildFile ("Wavetables").createDirectory();
        source.getChildFile ("Wavetables/w.wav").replaceWithText ("wave");
        source.getChildFile ("readme.txt").replaceWithText ("hi");

        Library library (dirs, lib.getChildFile ("library.json"));
        Library::Report report;
        CHECK (library.install (source, {}, both, report).wasOk() && report.added == 4 && report.skipped == 1);
        CHECK (dirs.synth.getChildFile ("Cool Pack/Presets/A.vital").existsAsFile());
        CHECK (dirs.fx.getChildFile ("Cool Pack/Presets/B.vialfx").existsAsFile());
        auto entries = library.scan();
        CHECK (entries.size() == 4 && entries[0].author == "me" && entries[0].style == "Bass");
        Library::Report again;
        CHECK (library.install (source, {}, both, again).wasOk() && again.added == 0 && again.same == 4);

        const auto bank = lib.getChildFile ("out.vitalbank");
        CHECK (library.exportBank (entries, bank).wasOk());
        const auto backup = lib.getChildFile ("backup.zip");
        CHECK (library.backup (backup).wasOk());

        CHECK (library.rename (entries[0], "Renamed").wasOk() && dirs.synth.getChildFile ("Cool Pack/Presets/Renamed.vital").existsAsFile());
        entries = library.scan();
        CHECK (library.moveToPack ({ entries[0] }, "Other").wasOk() && dirs.synth.getChildFile ("Other/Presets/Renamed.vital").existsAsFile());

        dirs.fx.getChildFile ("Cool Pack/Presets/B.vialfx").replaceWithText ("changed");
        Library reloaded (dirs, lib.getChildFile ("library.json"));
        int kept = 0;
        CHECK (reloaded.removePack ("Cool Pack", kept).wasOk() && kept == 1);
        CHECK (! dirs.synth.getChildFile ("Other/Presets/Renamed.vital").existsAsFile());
        CHECK (dirs.fx.getChildFile ("Cool Pack/Presets/B.vialfx").existsAsFile());

        Library::Report restored;
        CHECK (reloaded.install (backup, {}, both, restored).wasOk() && restored.added == 3 && restored.same == 1);
        Library::Report fromBank;
        CHECK (reloaded.install (bank, {}, both, fromBank).wasOk());
        CHECK (! Library::duplicates (reloaded.scan()).empty() || fromBank.added == 0);

        std::vector<CatalogPack> cat;
        CHECK (parsePresetCatalog (R"({"packs":[{"id":"a","name":"A","version":"1","url":"https://example.org/a.zip"},{"id":"b","name":"B","url":"http://x.y/b.zip"}]})", cat) && cat.size() == 1);
    }

    root.deleteRecursively();
    std::cout << (failures == 0 ? "All core tests passed" : "Core tests FAILED") << std::endl;
    // Against the real nightly assets, only when asked for (needs the network): VIAL_LIVE=1
    if (juce::SystemStats::getEnvironmentVariable ("VIAL_LIVE", {}) == "1")
    {
        Release live;
        live.assets.push_back ({ "effects.json", "https://github.com/asanielofficial/vialfx-bundle/releases/download/nightly/effects.json", {}, 0 });
        const auto fetched = fetchEffects (live, bundle);
        std::cout << "live: " << (fetched.wasOk() ? "ok" : fetched.getErrorMessage()) << ", " << live.effects.size() << " effects" << std::endl;
        CHECK (fetched.wasOk() && live.effectsKnown);
        for (auto& plugin : bundle.plugins)
            CHECK (std::find (live.effects.begin(), live.effects.end(), plugin) != live.effects.end());
        CHECK (live.effects.size() == bundle.plugins.size());
    }

    return failures == 0 ? 0 : 1;
}
