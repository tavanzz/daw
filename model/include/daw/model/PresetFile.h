#pragma once

#include "daw/model/Effect.h"

#include <juce_core/juce_core.h>

#include <utility>
#include <vector>

namespace daw::model
{

/** The version of preset files (".micpreset"), apart from the project format. */
inline constexpr int currentPresetVersion = 1;
inline const juce::String presetFileExtension{".micpreset"};

/** What a preset holds of an effect or instrument, built-in or plugin. */
struct EffectSettings
{
    juce::String type;
    std::vector<std::pair<juce::String, double>> parameters;
    std::vector<std::pair<juce::String, juce::File>> files; ///< samples, by key
    juce::MemoryBlock state;                                ///< a plugin's own
    std::optional<PluginReference> plugin;
};

/** As written into a preset file in folder: files in it are written relative to it. An
    effect is written the way projects write it. */
[[nodiscard]] juce::String toPresetJson(const EffectSettings& settings, const juce::File& folder);

/** Reads what toPresetJson() wrote; a message for the user if it cannot, also for a
    preset from a newer version. */
[[nodiscard]] juce::Result readPreset(const juce::String& json, const juce::File& folder,
                                      EffectSettings& settings);

} // namespace daw::model
