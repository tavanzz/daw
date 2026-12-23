#include "daw/controller/SampleLibrary.h"

#include "support/TestAudioFiles.h"

#include <catch2/catch_test_macros.hpp>

using daw::controller::SampleLibrary;

TEST_CASE("The sample library lists, searches and remembers the user's folders",
          "[controller][samples]")
{
    daw::test::TemporaryDirectory directory;
    const auto drums = directory.file("Drums");
    REQUIRE(drums.getChildFile("Kicks").createDirectory().wasOk());
    REQUIRE(drums.getChildFile("Kicks/Deep kick.wav").replaceWithText("x"));
    REQUIRE(drums.getChildFile("Loop 120.mp3").replaceWithText("x"));
    REQUIRE(drums.getChildFile("notes.txt").replaceWithText("x"));
    REQUIRE(drums.getChildFile("._Loop 120.wav").replaceWithText("x"));

    SampleLibrary library;
    library.addFolder(drums);
    library.addFolder(directory.file("Not there"));
    REQUIRE(library.waitForScan(5000));
    REQUIRE(library.getNumSamples() == 2);

    const auto found = library.search("kick deep");
    REQUIRE(found.size() == 1);
    CHECK(found[0].name == "Deep kick");
    CHECK(found[0].folder == "Drums/Kicks");
    CHECK(library.search("snare").empty());

    library.setFavourite(found[0].file, true);
    REQUIRE(library.search("", true).size() == 1);

    SampleLibrary again;
    again.fromJson(library.toJson());
    REQUIRE(again.waitForScan(5000));
    CHECK(again.getFolders() == library.getFolders());
    REQUIRE(again.search("", true).size() == 1);

    again.removeFolder(drums);
    REQUIRE(again.waitForScan(5000));
    CHECK(again.getNumSamples() == 0);

    again.fromJson("not json");
    CHECK(again.getFolders().isEmpty());
}
