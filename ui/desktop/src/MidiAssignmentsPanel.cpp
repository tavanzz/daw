#include "daw/ui/desktop/MidiAssignmentsPanel.h"

#include "daw/ui/desktop/ThemedLookAndFeel.h"

namespace daw::ui::desktop
{

namespace
{
using controller::TransportAction;

constexpr int rowHeight = 30;
constexpr std::array<const char*, 4> transportNames{"Play", "Stop", "Record", "Loop"};
} // namespace

MidiAssignmentsPanel::MidiAssignmentsPanel(controller::MidiControl& midiControl) : control(midiControl)
{
    heading.setText("MIDI Assignments", juce::dontSendNotification);
    ThemedLookAndFeel::setFontRole(heading, appearance::FontRole::title);
    addAndMakeVisible(heading);

    learn.onClick = [this]
    {
        control.setLearning(learn.getToggleState());
        refresh();
    };
    addAndMakeVisible(learn);

    for (std::size_t index = 0; index < transport.size(); ++index)
    {
        transport[index].setButtonText(transportNames[index]);
        transport[index].onClick = [this, index]
        {
            control.chooseTransport(static_cast<TransportAction>(index));
            refresh();
        };
        addAndMakeVisible(transport[index]);
    }

    status.setMinimumHorizontalScale(1.0f);
    addAndMakeVisible(status);
    viewport.setViewedComponent(&list, false);
    viewport.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport);

    setSize(440, 420);
    refresh();
    startTimerHz(10);
}

MidiAssignmentsPanel::~MidiAssignmentsPanel()
{
    control.setLearning(false);
}

void MidiAssignmentsPanel::refresh()
{
    control.update();
    learn.setToggleState(control.isLearning(), juce::dontSendNotification);
    for (auto& button : transport)
        button.setEnabled(control.isLearning());

    juce::String text = "Switch Learn on to assign a knob or a button.";
    if (control.isLearning())
        text = control.getChosen() ? control.getChosen()->describe() + ": now move a knob or press a button."
                                   : juce::String("Move a control, or choose a transport button above.");
    status.setText(text, juce::dontSendNotification);

    juce::StringArray lines;
    for (const auto& [channel, number, target] : control.getAssignments())
        lines.add("CC " + juce::String(number) + ", channel " + juce::String(channel + 1) + ": " +
                  target.describe());
    if (const auto all = lines.joinIntoString("\n"); all != shown || rows.size() != static_cast<std::size_t>(lines.size()))
    {
        shown = all;
        rows.clear();
        for (int index = 0; index < lines.size(); ++index)
        {
            auto row = std::make_unique<Row>();
            row->text.setText(lines[index], juce::dontSendNotification);
            row->remove.onClick = [this, index]
            {
                // Later: the refresh deletes this button.
                juce::MessageManager::callAsync(
                    [safe = juce::Component::SafePointer<MidiAssignmentsPanel>(this), index]
                    {
                        if (safe != nullptr)
                        {
                            safe->control.remove(index);
                            safe->refresh();
                        }
                    });
            };
            list.addAndMakeVisible(row->text);
            list.addAndMakeVisible(row->remove);
            rows.push_back(std::move(row));
        }
        layoutRows();
    }
}

void MidiAssignmentsPanel::layoutRows()
{
    const int width = std::max(0, viewport.getWidth() - viewport.getScrollBarThickness());
    list.setSize(width, static_cast<int>(rows.size()) * rowHeight);
    int y = 0;
    for (const auto& row : rows)
    {
        auto area = juce::Rectangle<int>(0, y, width, rowHeight).reduced(0, 2);
        row->remove.setBounds(area.removeFromRight(80));
        row->text.setBounds(area);
        y += rowHeight;
    }
}

void MidiAssignmentsPanel::resized()
{
    auto area = getLocalBounds().reduced(14);
    heading.setBounds(area.removeFromTop(30));
    area.removeFromTop(6);
    learn.setBounds(area.removeFromTop(28));
    area.removeFromTop(6);
    auto buttons = area.removeFromTop(28);
    for (auto& button : transport)
    {
        button.setBounds(buttons.removeFromLeft(96));
        buttons.removeFromLeft(8);
    }
    area.removeFromTop(8);
    status.setBounds(area.removeFromTop(40));
    area.removeFromTop(8);
    viewport.setBounds(area);
    layoutRows();
}

void MidiAssignmentsPanel::paint(juce::Graphics& g)
{
    ThemedLookAndFeel::get(*this).drawPanel(g, getLocalBounds().toFloat(), appearance::ColourRole::panel,
                                            false);
}

} // namespace daw::ui::desktop
