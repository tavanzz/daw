#pragma once

#include "daw/engine/rt/SpscQueue.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <memory>

namespace daw::engine
{

/** A sound to listen to before using it, at the device's rate, one or two channels. */
struct AuditionClip
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 0.0;
    float gain = 1.0f;
};

/**
    Plays one AuditionClip at a time over the output, whatever the transport does. A new
    one, or stop(), fades the one playing out over 5 ms. The clips it is done with go back
    to the message thread to be freed.
*/
class Audition
{
public:
    static constexpr double fadeSeconds = 0.005;

    Audition() = default;
    /** With the audio device stopped. */
    ~Audition();

    Audition(const Audition&) = delete;
    Audition& operator=(const Audition&) = delete;

    /** Message thread. False if too many are waiting. */
    bool play(std::unique_ptr<AuditionClip> clip);
    /** Message thread. */
    bool stop();
    /** Message thread: frees what was played. */
    void collectGarbage();
    /** Any thread: as of the last block. */
    [[nodiscard]] bool isPlaying() const noexcept
    {
        return playing.load(std::memory_order_relaxed);
    }

    /** Audio thread: adds what plays to the output. A clip at another rate is dropped, as
        is everything while not allowed. */
    void render(juce::AudioBuffer<float>& output, double sampleRate, bool allowed) noexcept;

private:
    void retire(AuditionClip*& clip) noexcept;

    rt::SpscQueue<AuditionClip*, 16> incoming; // nullptr: stop
    rt::SpscQueue<AuditionClip*, 64> retired;
    // Audio thread only.
    AuditionClip* current = nullptr;
    AuditionClip* next = nullptr;
    bool fadingOut = false;
    int position = 0;
    int fadeLeft = 0;
    std::atomic<bool> playing{false};
};

} // namespace daw::engine
