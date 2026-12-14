#include "../src/Core.h"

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
