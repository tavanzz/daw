#pragma once

#include "daw/controller/MidiControl.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <vector>

namespace daw::ui::desktop
{

/** The MIDI controller assignments of this computer: learning new ones (switch Learn on,
    move a control or choose a transport button, then the knob) and removing them.
    Closing the panel ends learning. */
class MidiAssignmentsPanel final : public juce::Component, private juce::Timer
{
public:
    explicit MidiAssignmentsPanel(controller::MidiControl& midiControl);
    ~MidiAssignmentsPanel() override;

    /** Shows the assignments and what is being learnt (also on a timer). */
    void refresh();

    [[nodiscard]] juce::ToggleButton& getLearnToggle() noexcept { return learn; }
    [[nodiscard]] int getNumRows() const noexcept { return static_cast<int>(rows.size()); }

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    struct Row
    {
        juce::Label text;
        juce::TextButton remove{"Remove"};
    };

    void timerCallback() override { refresh(); }
    void layoutRows();

    controller::MidiControl& control;
    juce::Label heading;
    juce::ToggleButton learn{"Learn"};
    std::array<juce::TextButton, 4> transport;
    juce::Label status;
    juce::Viewport viewport;
    juce::Component list;
    std::vector<std::unique_ptr<Row>> rows;
    juce::String shown;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MidiAssignmentsPanel)
};

} // namespace daw::ui::desktop
