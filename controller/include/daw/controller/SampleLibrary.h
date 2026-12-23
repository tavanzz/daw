#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace daw::controller
{

/** An audio file of the sample library. */
struct LibrarySample
{
    juce::File file;
    juce::String name;   ///< without its extension
    juce::String folder; ///< the chosen folder's name, then the way to the file
    bool favourite = false;
};

/**
    The audio files in the folders the user chose, listed on worker threads (macOS may
    hold a read in Documents or Downloads until the user answers, and the message thread
    must not wait for that). Folders and favourites are kept by the app as JSON.

    Message thread.
*/
class SampleLibrary
{
public:
    /** More files than this are not listed. */
    static constexpr int maximumFiles = 20000;

    SampleLibrary();
    ~SampleLibrary();

    SampleLibrary(const SampleLibrary&) = delete;
    SampleLibrary& operator=(const SampleLibrary&) = delete;

    /** Folders not there stay (a drive not plugged in) and list nothing. */
    void addFolder(const juce::File& folder);
    void removeFolder(const juce::File& folder);
    [[nodiscard]] const juce::Array<juce::File>& getFolders() const noexcept { return folders; }

    /** Lists the folders again. */
    void rescan();
    [[nodiscard]] bool isScanning() const noexcept;
    /** Takes in a finished listing; true if the list changed. */
    bool update();
    /** Waits for the listing to finish, then update(). Tests. */
    bool waitForScan(int timeoutMilliseconds);

    /** The files whose name or folder holds every word of the text, sorted by folder
        and name. */
    [[nodiscard]] std::vector<LibrarySample> search(const juce::String& text,
                                                    bool favouritesOnly = false) const;
    [[nodiscard]] int getNumSamples() const noexcept { return static_cast<int>(samples.size()); }
    /** Changes whenever search() may answer differently. */
    [[nodiscard]] int getRevision() const noexcept { return revision; }

    void setFavourite(const juce::File& file, bool favourite);

    /** The folders and favourites. */
    [[nodiscard]] juce::String toJson() const;
    /** Reading never fails: what is not understood is left out. Lists the folders. */
    void fromJson(const juce::String& json);

private:
    struct Shared
    {
        std::atomic<int> generation{0};
        std::atomic<int> running{0};
        std::mutex lock;
        int finishedGeneration = -1;
        std::vector<LibrarySample> finished;
    };

    juce::Array<juce::File> folders;
    std::set<juce::String> favourites;
    std::vector<LibrarySample> samples;
    int revision = 0;
    // A job blocked on a folder outlives a new listing, so what it writes into is shared.
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    juce::ThreadPool workers{2};
};

} // namespace daw::controller
