#pragma once

#include "daw/controller/Session.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace daw::ui::desktop
{

/** The "Presets" button of an effect or instrument editor: its saved presets, and saving
    what it holds now as a new one. */
class PresetButton final : public juce::TextButton
{
public:
    PresetButton(controller::Session& sessionToEdit, model::ObjectId effect);

    void clicked() override;

private:
    void askName();
    void report(const juce::Result& result);

    controller::Session& session;
    const model::ObjectId effectId;
    std::unique_ptr<juce::AlertWindow> nameWindow;
};

} // namespace daw::ui::desktop
