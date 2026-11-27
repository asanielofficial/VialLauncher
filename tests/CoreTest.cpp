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

    Release f { "1.5", { { "VialFX-1.5-macos-au.zip", {}, {}, 0 } } };
    CHECK (findAsset (f, fx, Os::mac, "component") != nullptr);
    CHECK (findAsset (f, fx, Os::mac, "vst3") == nullptr);

    CHECK (isTrustedUrl ("https://github.com/asanielofficial/vialsynth/releases/download/v1.2/a.zip", synth));
    CHECK (! isTrustedUrl ("https://example.com/a.zip", synth));
    CHECK (! isTrustedUrl ("http://github.com/asanielofficial/vialsynth/releases/download/v1/a.zip", synth));

    // zip -> extract -> find -> install -> update -> uninstall
    const auto source = root.getChildFile ("plugin.bin");
    source.replaceWithText ("v1");
    const auto zip = root.getChildFile ("a.zip");
    makeZip (zip, source, "VialFX-Bundle/VST3/Vial Delay.vst3/Contents/lib.so");
    CHECK (extractArchive (zip, root.getChildFile ("x")).wasOk());
    const auto found = findPlugin (root.getChildFile ("x"), "Vial Delay", "vst3");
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
    CHECK (findPlugin (root.getChildFile ("t"), "Vial Delay", "vst3").exists());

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
        CHECK (uninstall (m, "bundle", "Vial Delay", "vst3").wasOk());
        CHECK (! target.exists() && m.find ("bundle", "Vial Delay", "vst3") == nullptr);

        // a tampered record must not delete an unrelated folder
        m.put ({ "bundle", "Vial EQ", "vst3", "1.3", root.getChildFile ("x") });
        CHECK (uninstall (m, "bundle", "Vial EQ", "vst3").failed());
        CHECK (root.getChildFile ("x").exists());
    }
    record.replaceWithText ("not json");
    Manifest broken (record);
    CHECK (! broken.isReadable() && ! broken.put ({ "a", "b", "vst3", "1", target }));
    CHECK (record.loadFileAsString() == "not json");

    root.deleteRecursively();
    std::cout << (failures == 0 ? "All core tests passed" : "Core tests FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
