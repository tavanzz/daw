#include "daw/ui/desktop/SidechainButton.h"

#include <vector>

namespace daw::ui::desktop
{

SidechainButton::SidechainButton(controller::Session& sessionToEdit, model::ObjectId effect)
    : session(sessionToEdit)
    , effectId(effect)
{
    setWantsKeyboardFocus(false);
    onClick = [this] { showMenu(); };
}

void SidechainButton::refresh()
{
    const auto effect = session.getEffect(effectId);
    if (!effect)
        return;
    const int key = session.getProject().indexOfTrack(effect->getSidechain());
    setButtonText("Sidechain: " + (key >= 0 ? session.getProject().getTrack(key).getName()
                                            : juce::String("none")));
}

void SidechainButton::showMenu()
{
    const auto effect = session.getEffect(effectId);
    if (!effect)
        return;
    const auto current = effect->getSidechain();
    const auto& project = session.getProject();

    juce::PopupMenu menu;
    menu.addItem(1, "None", true, current == 0);
    menu.addSeparator();
    std::vector<model::ObjectId> tracks;
    for (int t = 0; t < project.getNumTracks(); ++t)
    {
        const auto track = project.getTrack(t);
        tracks.push_back(track.getId());
        menu.addItem(t + 2, track.getName(), session.canSidechain(effectId, track.getId()),
                     current == track.getId());
    }
    const juce::Component::SafePointer<SidechainButton> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                       [safe, tracks](int choice) {
                           if (safe == nullptr)
                               return;
                           if (choice == 1)
                               safe->session.setSidechain(safe->effectId, 0);
                           else if (choice > 1 && static_cast<std::size_t>(choice - 2) < tracks.size())
                               safe->session.setSidechain(safe->effectId,
                                                          tracks[static_cast<std::size_t>(choice - 2)]);
                       });
}

} // namespace daw::ui::desktop
