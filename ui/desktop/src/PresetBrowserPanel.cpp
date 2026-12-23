#include "daw/ui/desktop/PresetBrowserPanel.h"

#include "daw/controller/Presets.h"
#include "daw/ui/desktop/EffectSlots.h"
#include "daw/ui/desktop/ThemedLookAndFeel.h"

#include <algorithm>

namespace daw::ui::desktop
{

PresetBrowserPanel::PresetBrowserPanel(controller::Session& sessionToEdit)
    : session(sessionToEdit)
{
    searchField.onTextChange = [this] { search(); };
    addAndMakeVisible(searchField);
    list.setModel(this);
    list.setRowHeight(34);
    addAndMakeVisible(list);
    ThemedLookAndFeel::setFontRole(footer, appearance::FontRole::caption);
    ThemedLookAndFeel::setColourRole(footer, appearance::ColourRole::textSecondary);
    addAndMakeVisible(footer);
    lookAndFeelChanged();
}

PresetBrowserPanel::~PresetBrowserPanel()
{
    list.setModel(nullptr);
}

void PresetBrowserPanel::lookAndFeelChanged()
{
    searchField.setTextToShowWhenEmpty(
        "Search", ThemedLookAndFeel::get(*this).colour(appearance::ColourRole::textSecondary));
}

void PresetBrowserPanel::visibilityChanged()
{
    if (isVisible())
        rescan();
}

void PresetBrowserPanel::rescan()
{
    shownRevision = session.getPresetsRevision();
    all.clear();
    const auto root = session.getPresetsFolder();
    if (root != juce::File())
        for (const auto& folder : root.findChildFiles(juce::File::findDirectories, false))
            for (const auto& file : controller::listPresets(folder))
            {
                model::EffectSettings settings;
                if (controller::loadPreset(file, settings).failed())
                    continue;
                const auto kind = settings.plugin ? settings.plugin->name : effectTypeName(settings.type);
                all.push_back({file, file.getFileNameWithoutExtension(), kind});
            }
    std::sort(all.begin(), all.end(), [](const Item& a, const Item& b) {
        const int byKind = a.kind.compareNatural(b.kind);
        return byKind != 0 ? byKind < 0 : a.name.compareNatural(b.name) < 0;
    });
    search();
}

void PresetBrowserPanel::search()
{
    const auto words = juce::StringArray::fromTokens(searchField.getText(), " ", {});
    items.clear();
    for (const auto& item : all)
    {
        const auto text = item.kind + " " + item.name;
        if (std::all_of(words.begin(), words.end(),
                        [&text](const juce::String& word) { return text.containsIgnoreCase(word); }))
            items.push_back(item);
    }
    footer.setText(juce::String(static_cast<int>(items.size())) + " presets", juce::dontSendNotification);
    list.updateContent();
    list.repaint();
}

int PresetBrowserPanel::getNumRows()
{
    return static_cast<int>(items.size());
}

void PresetBrowserPanel::paintListBoxItem(int row, juce::Graphics& g, int rowWidth, int height, bool selected)
{
    if (row < 0 || row >= static_cast<int>(items.size()))
        return;
    const auto& item = items[static_cast<std::size_t>(row)];
    const auto& look = ThemedLookAndFeel::get(*this);
    auto area = juce::Rectangle<int>(0, 0, rowWidth, height).reduced(2, 1);
    if (selected)
    {
        g.setColour(look.colour(appearance::ColourRole::raised));
        g.fillPath(look.shapeOf(area.toFloat(), CornerSize::small));
    }
    area.removeFromLeft(6);
    g.setFont(look.font(appearance::FontRole::label));
    g.setColour(look.colour(appearance::ColourRole::text));
    g.drawText(item.name, area.removeFromTop(area.getHeight() / 2 + 2), juce::Justification::bottomLeft, true);
    g.setFont(look.font(appearance::FontRole::caption));
    g.setColour(look.colour(appearance::ColourRole::textSecondary));
    g.drawText(item.kind, area, juce::Justification::topLeft, true);
}

void PresetBrowserPanel::listBoxItemClicked(int row, const juce::MouseEvent& event)
{
    if (!event.mods.isPopupMenu() || row < 0 || row >= static_cast<int>(items.size()))
        return;
    const auto file = items[static_cast<std::size_t>(row)].file;
    juce::PopupMenu menu;
    menu.addItem("Move to the Bin", [this, file] {
        static_cast<void>(file.moveToTrash());
        rescan();
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(list).withMousePosition());
}

void PresetBrowserPanel::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (row >= 0 && row < static_cast<int>(items.size()) && onUse)
        onUse(items[static_cast<std::size_t>(row)].file);
}

juce::var PresetBrowserPanel::getDragSourceDescription(const juce::SparseSet<int>& rows)
{
    const int row = rows.isEmpty() ? -1 : rows[0];
    if (row < 0 || row >= static_cast<int>(items.size()))
        return {};
    return dragPrefix + items[static_cast<std::size_t>(row)].file.getFullPathName();
}

void PresetBrowserPanel::resized()
{
    auto area = getLocalBounds().reduced(8);
    searchField.setBounds(area.removeFromTop(26));
    area.removeFromTop(6);
    footer.setBounds(area.removeFromBottom(20));
    area.removeFromBottom(4);
    list.setBounds(area);
}

void PresetBrowserPanel::paint(juce::Graphics& g)
{
    ThemedLookAndFeel::get(*this).drawPanel(g, getLocalBounds().toFloat(), appearance::ColourRole::panel, false);
}

} // namespace daw::ui::desktop
