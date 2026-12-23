#pragma once

#include "daw/controller/Session.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace daw::ui::desktop
{

/** "Sidechain: <track>" in an effect's editor: a click chooses the track that keys the
    effect. For effects that take a sidechain (the compressor, plugins with one). */
class SidechainButton final : public juce::TextButton
{
public:
    SidechainButton(controller::Session& sessionToEdit, model::ObjectId effect);

    /** Names the current source. */
    void refresh();

private:
    void showMenu();

    controller::Session& session;
    const model::ObjectId effectId;
};

} // namespace daw::ui::desktop
