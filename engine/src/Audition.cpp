#include "daw/engine/Audition.h"

#include <algorithm>
#include <cmath>

namespace daw::engine
{

Audition::~Audition()
{
    while (const auto clip = incoming.pop())
        delete *clip;
    collectGarbage();
    delete current;
    delete next;
}

bool Audition::play(std::unique_ptr<AuditionClip> clip)
{
    collectGarbage();
    if (clip == nullptr || !incoming.push(clip.get()))
        return false;
    static_cast<void>(clip.release()); // the audio thread sends it back
    return true;
}

bool Audition::stop()
{
    return incoming.push(nullptr);
}

void Audition::collectGarbage()
{
    while (const auto clip = retired.pop())
        delete *clip;
}

void Audition::retire(AuditionClip*& clip) noexcept
{
    // Never full: play() empties it first, and only so many clips can be on their way.
    if (clip != nullptr && retired.push(clip))
        clip = nullptr;
}

void Audition::render(juce::AudioBuffer<float>& output, double sampleRate, bool allowed) noexcept
{
    const int fadeLength = std::max(1, static_cast<int>(std::lround(fadeSeconds * sampleRate)));
    while (const auto command = incoming.pop())
    {
        retire(next);
        next = *command;
        if (current != nullptr && !fadingOut)
        {
            fadingOut = true;
            fadeLeft = fadeLength;
        }
    }
    if (!allowed)
    {
        retire(current);
        retire(next);
    }

    const int channels = output.getNumChannels();
    for (int done = 0; done < output.getNumSamples();)
    {
        if (current == nullptr)
        {
            if (next == nullptr)
                break;
            current = next;
            next = nullptr;
            fadingOut = false;
            position = 0;
        }

        const int length = current->audio.getNumSamples();
        int count = std::min(output.getNumSamples() - done, length - position);
        if (fadingOut)
            count = std::min(count, fadeLeft);
        if (count <= 0 || current->audio.getNumChannels() == 0
            || !juce::exactlyEqual(current->sampleRate, sampleRate))
        {
            retire(current);
            continue;
        }

        const float* const left = current->audio.getReadPointer(0);
        const float* const right =
            current->audio.getReadPointer(current->audio.getNumChannels() > 1 ? 1 : 0);
        for (int i = 0; i < count; ++i)
        {
            float gain = current->gain;
            if (fadingOut)
                gain *= static_cast<float>(fadeLeft - i) / static_cast<float>(fadeLength);
            // A sound cut short must not end in a step.
            if (const int remaining = length - position - i; remaining < fadeLength)
                gain *= static_cast<float>(remaining) / static_cast<float>(fadeLength);
            const float l = left[position + i] * gain;
            const float r = right[position + i] * gain;
            if (channels >= 2)
            {
                output.getWritePointer(0)[done + i] += l;
                output.getWritePointer(1)[done + i] += r;
            }
            else if (channels == 1)
            {
                output.getWritePointer(0)[done + i] += 0.5f * (l + r);
            }
        }
        position += count;
        done += count;
        if (fadingOut)
            fadeLeft -= count;
        if (position >= length || (fadingOut && fadeLeft <= 0))
            retire(current);
    }
    playing.store(current != nullptr || next != nullptr, std::memory_order_relaxed);
}

} // namespace daw::engine
