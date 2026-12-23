#pragma once

#include "daw/model/PresetFile.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace daw::controller
{

/** The folder of the presets of what the settings are for, under root: one per built-in
    type and per plugin. */
[[nodiscard]] juce::File presetFolder(const juce::File& root, const model::EffectSettings& settings);

/** The presets of that folder, sorted by name. */
[[nodiscard]] std::vector<juce::File> listPresets(const juce::File& folder);

/** Saves the settings as "<name>.micpreset" in their folder, replacing one of that name.
    Sample files are copied into "<name> samples" beside it, so that moving or deleting the
    originals does not break the preset. */
[[nodiscard]] juce::Result savePreset(const juce::File& root, const juce::String& name,
                                      const model::EffectSettings& settings);

[[nodiscard]] juce::Result loadPreset(const juce::File& file, model::EffectSettings& settings);

} // namespace daw::controller
