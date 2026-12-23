#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <set>

namespace daw::controller
{

/**
    The stretched copies of audio files that stretched clips play, rendered on a worker
    thread into a folder of its own (engine::io::stretchFile). A copy is named after the
    file's path, size and date and the stretch, so it is made once and made again if the
    file changes. Copies unused for 30 days are deleted. Never part of a project.

    Used from one thread (but for the rendering it does itself).
*/
class StretchCache
{
public:
    explicit StretchCache(juce::File folderToUse = defaultFolder());
    ~StretchCache();

    StretchCache(const StretchCache&) = delete;
    StretchCache& operator=(const StretchCache&) = delete;

    [[nodiscard]] static juce::File defaultFolder();
    [[nodiscard]] const juce::File& getFolder() const noexcept { return folder; }

    /** The file to play for source at this stretch: source itself at 1, else its copy. If
        there is no copy yet, one is started and the result is empty (as for one that could
        not be stretched: hasFailed()). A missing source is returned as it is, to be
        reported missing like any file. */
    [[nodiscard]] juce::File get(const juce::File& source, double stretch);

    /** As get(), but renders the copy now, on this thread, if there is none. progress
        returning false stops it. */
    [[nodiscard]] juce::Result render(const juce::File& source, double stretch,
                                      const std::function<bool(double)>& progress = {});

    /** The copy of source at this stretch could not be made (not tried again this run). */
    [[nodiscard]] bool hasFailed(const juce::File& source, double stretch) const;

    /** How many copies were finished since the last call. */
    [[nodiscard]] int takeFinished() noexcept { return state->finished.exchange(0); }
    [[nodiscard]] bool isRendering() const noexcept { return state->running.load() > 0; }
    /** Why a copy could not be made, once; empty if none failed. */
    [[nodiscard]] juce::String takeProblem();

private:
    struct State
    {
        std::atomic<int> finished{0};
        std::atomic<int> running{0};
        std::atomic<bool> stop{false};
        std::mutex lock;
        std::set<juce::String> pending; // by target path
        std::set<juce::String> failed;
        juce::String problem;
    };

    [[nodiscard]] juce::File fileFor(const juce::File& source, double stretch) const;
    void prune() const;

    juce::File folder;
    std::shared_ptr<State> state = std::make_shared<State>();
    std::set<juce::String> touched; // copies marked as used in this run
    juce::ThreadPool worker{juce::ThreadPoolOptions{}.withNumberOfThreads(1).withThreadName("Stretch")};
};

} // namespace daw::controller
