#include "daw/ui/desktop/PresetButton.h"

#include "daw/controller/Presets.h"
#include "daw/ui/desktop/Alerts.h"

namespace daw::ui::desktop
{

PresetButton::PresetButton(controller::Session& sessionToEdit, model::ObjectId effect)
    : juce::TextButton("Presets")
    , session(sessionToEdit)
    , effectId(effect)
{
    setWantsKeyboardFocus(false);
}

void PresetButton::clicked()
{
    const auto root = session.getPresetsFolder();
    const auto settings = session.getEffectSettings(effectId);
    juce::PopupMenu menu;
    const juce::Component::SafePointer<PresetButton> self(this);
    if (settings && root != juce::File())
        for (const auto& file : controller::listPresets(controller::presetFolder(root, *settings)))
            menu.addItem(file.getFileNameWithoutExtension(), [self, file] {
                if (self == nullptr)
                    return;
                model::EffectSettings loaded;
                auto result = controller::loadPreset(file, loaded);
                if (result.wasOk())
                    result = self->session.applyPreset(self->effectId, loaded);
                self->report(result);
            });
    if (menu.getNumItems() > 0)
        menu.addSeparator();
    menu.addItem("Save Preset...", settings.has_value() && root != juce::File(), false, [self] {
        if (self != nullptr)
            self->askName();
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this));
}

void PresetButton::askName()
{
    nameWindow = std::make_unique<juce::AlertWindow>("Save Preset", "Its name:",
                                                     juce::MessageBoxIconType::NoIcon, this);
    nameWindow->addTextEditor("name", {});
    nameWindow->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    nameWindow->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    const juce::Component::SafePointer<PresetButton> self(this);
    nameWindow->enterModalState(true, juce::ModalCallbackFunction::create([self](int chosen) {
        if (self == nullptr || self->nameWindow == nullptr)
            return;
        const auto name = self->nameWindow->getTextEditorContents("name");
        self->nameWindow->setVisible(false);
        const auto settings = self->session.getEffectSettings(self->effectId);
        if (chosen == 1 && settings)
        {
            self->report(controller::savePreset(self->session.getPresetsFolder(), name, *settings));
            self->session.notePresetsChanged();
        }
    }));
}

void PresetButton::report(const juce::Result& result)
{
    if (result.failed())
        showAlert(juce::MessageBoxOptions()
                      .withIconType(juce::MessageBoxIconType::WarningIcon)
                      .withTitle("Presets")
                      .withMessage(result.getErrorMessage())
                      .withButton("OK")
                      .withAssociatedComponent(this));
}

} // namespace daw::ui::desktop
