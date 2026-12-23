#include "daw/ui/desktop/SampleBrowserPanel.h"

#include "daw/services/UserSettings.h"
#include "daw/ui/desktop/ThemedLookAndFeel.h"

namespace daw::ui::desktop
{

namespace
{

constexpr int rowHeight = 34;
constexpr int starWidth = 26;

} // namespace

SampleBrowserPanel::SampleBrowserPanel(controller::Session& sessionToHear)
    : session(sessionToHear)
{
    addButton.onClick = [this] { chooseFolder(); };
    addAndMakeVisible(addButton);
    foldersButton.onClick = [this] { showFolderMenu(); };
    addAndMakeVisible(foldersButton);

    searchField.onTextChange = [this] { search(); };
    addAndMakeVisible(searchField);

    previewButton.setToggleState(true, juce::dontSendNotification);
    previewButton.onClick = [this] {
        if (!previewButton.getToggleState())
            session.stopAudition();
        save();
    };
    addAndMakeVisible(previewButton);
    volume.setSliderStyle(juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    volume.setRange(-36.0, 0.0, 0.5);
    volume.setValue(-9.0, juce::dontSendNotification);
    volume.setTooltip("Preview volume");
    volume.onDragEnd = [this] { save(); };
    addAndMakeVisible(volume);

    favouritesButton.onClick = [this] { search(); };
    addAndMakeVisible(favouritesButton);

    list.setModel(this);
    list.setRowHeight(rowHeight);
    addAndMakeVisible(list);

    ThemedLookAndFeel::setFontRole(footer, appearance::FontRole::caption);
    ThemedLookAndFeel::setColourRole(footer, appearance::ColourRole::textSecondary);
    addAndMakeVisible(footer);

    // Space must still reach the transport.
    for (juce::Component* component : {static_cast<juce::Component*>(&addButton),
                                       static_cast<juce::Component*>(&foldersButton),
                                       static_cast<juce::Component*>(&previewButton),
                                       static_cast<juce::Component*>(&favouritesButton),
                                       static_cast<juce::Component*>(&volume)})
        component->setWantsKeyboardFocus(false);
    lookAndFeelChanged();
    search();
}

SampleBrowserPanel::~SampleBrowserPanel()
{
    list.setModel(nullptr);
}

void SampleBrowserPanel::setSettings(services::UserSettings* settingsToUse)
{
    settings = settingsToUse;
    if (settings == nullptr)
        return;
    library.fromJson(settings->getSampleLibrary());
    const auto preview = juce::JSON::parse(settings->getSamplePreview());
    previewButton.setToggleState(static_cast<bool>(preview.getProperty("on", true)),
                                 juce::dontSendNotification);
    volume.setValue(static_cast<double>(preview.getProperty("volume", -9.0)),
                    juce::dontSendNotification);
    search();
}

void SampleBrowserPanel::save()
{
    if (settings == nullptr)
        return;
    settings->setSampleLibrary(library.toJson());
    auto* preview = new juce::DynamicObject();
    preview->setProperty("on", previewButton.getToggleState());
    preview->setProperty("volume", volume.getValue());
    settings->setSamplePreview(juce::JSON::toString(juce::var(preview), true));
}

void SampleBrowserPanel::lookAndFeelChanged()
{
    searchField.setTextToShowWhenEmpty(
        "Search", ThemedLookAndFeel::get(*this).colour(appearance::ColourRole::textSecondary));
}

void SampleBrowserPanel::visibilityChanged()
{
    if (!isVisible())
        session.stopAudition();
}

float SampleBrowserPanel::gain() const
{
    return juce::Decibels::decibelsToGain(static_cast<float>(volume.getValue()));
}

void SampleBrowserPanel::refresh()
{
    library.update();
    if (library.getRevision() != shownRevision)
        search();
    const auto line = library.isScanning() ? juce::String("Reading folders...")
                      : library.getFolders().isEmpty()
                          ? juce::String("Add a folder of samples")
                          : juce::String(library.getNumSamples()) + (library.getNumSamples() == 1 ? " file" : " files");
    if (footer.getText() != line)
        footer.setText(line, juce::dontSendNotification);
}

void SampleBrowserPanel::search()
{
    shownRevision = library.getRevision();
    items = library.search(searchField.getText(), favouritesButton.getToggleState());
    list.updateContent();
    list.repaint();
}

void SampleBrowserPanel::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser>("Add a folder of samples");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                         [this](const juce::FileChooser& chosen) {
                             const auto folder = chosen.getResult();
                             if (folder == juce::File())
                                 return;
                             library.addFolder(folder);
                             save();
                         });
}

void SampleBrowserPanel::showFolderMenu()
{
    juce::PopupMenu menu;
    for (const auto& folder : library.getFolders())
        menu.addItem("Remove " + folder.getFileName(), [this, folder] {
            library.removeFolder(folder);
            save();
            search();
        });
    menu.addSeparator();
    menu.addItem("Read Folders Again", [this] { library.rescan(); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(foldersButton));
}

int SampleBrowserPanel::getNumRows()
{
    return static_cast<int>(items.size());
}

void SampleBrowserPanel::paintListBoxItem(int row, juce::Graphics& g, int rowWidth, int height, bool selected)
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

    const auto star = area.removeFromRight(starWidth).toFloat();
    juce::Path shape;
    shape.addStar(star.getCentre(), 5, 3.2f, 7.5f, 0.0f);
    g.setColour(look.colour(item.favourite ? appearance::ColourRole::highlight
                                           : appearance::ColourRole::textSecondary));
    if (item.favourite)
        g.fillPath(shape);
    else
        g.strokePath(shape, juce::PathStrokeType(1.0f));

    area.removeFromLeft(6);
    g.setFont(look.font(appearance::FontRole::label));
    g.setColour(look.colour(appearance::ColourRole::text));
    g.drawText(item.name, area.removeFromTop(area.getHeight() / 2 + 2), juce::Justification::bottomLeft, true);
    g.setFont(look.font(appearance::FontRole::caption));
    g.setColour(look.colour(appearance::ColourRole::textSecondary));
    g.drawText(item.folder + "  |  " + item.file.getFileExtension().substring(1).toUpperCase(), area,
               juce::Justification::topLeft, true);
}

void SampleBrowserPanel::listBoxItemClicked(int row, const juce::MouseEvent& event)
{
    if (row < 0 || row >= static_cast<int>(items.size()))
        return;
    const auto item = items[static_cast<std::size_t>(row)];
    if (event.x >= list.getVisibleRowWidth() - starWidth)
    {
        library.setFavourite(item.file, !item.favourite);
        save();
        search();
        return;
    }
    if (previewButton.getToggleState())
        session.audition(item.file, gain());
}

void SampleBrowserPanel::listBoxItemDoubleClicked(int row, const juce::MouseEvent& event)
{
    if (row < 0 || row >= static_cast<int>(items.size()) || event.x >= list.getVisibleRowWidth() - starWidth)
        return;
    session.stopAudition();
    if (onImport)
        onImport(items[static_cast<std::size_t>(row)].file);
}

juce::var SampleBrowserPanel::getDragSourceDescription(const juce::SparseSet<int>& rows)
{
    const int row = rows.isEmpty() ? -1 : rows[0];
    if (row < 0 || row >= static_cast<int>(items.size()))
        return {};
    return dragPrefix + items[static_cast<std::size_t>(row)].file.getFullPathName();
}

void SampleBrowserPanel::resized()
{
    auto area = getLocalBounds().reduced(8);
    auto top = area.removeFromTop(24);
    addButton.setBounds(top.removeFromLeft((top.getWidth() - 6) * 3 / 5));
    top.removeFromLeft(6);
    foldersButton.setBounds(top);
    area.removeFromTop(6);
    searchField.setBounds(area.removeFromTop(26));
    area.removeFromTop(6);
    auto preview = area.removeFromTop(24);
    previewButton.setBounds(preview.removeFromLeft(90));
    volume.setBounds(preview);
    area.removeFromTop(4);
    favouritesButton.setBounds(area.removeFromTop(24));
    area.removeFromTop(6);
    footer.setBounds(area.removeFromBottom(20));
    area.removeFromBottom(4);
    list.setBounds(area);
}

void SampleBrowserPanel::paint(juce::Graphics& g)
{
    ThemedLookAndFeel::get(*this).drawPanel(g, getLocalBounds().toFloat(), appearance::ColourRole::panel, false);
}

} // namespace daw::ui::desktop
