#pragma once

#include "daw/ui/desktop/AnimationLink.h"
#include "daw/ui/desktop/ArrangeState.h"
#include "daw/ui/desktop/AutomationLanes.h"
#include "daw/ui/desktop/ThemedLookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace daw::ui::desktop
{

/**
    The tracks' clips on the timeline, with the grid, the loop region and the
    playhead.

    - Click a clip to select it (Shift adds to the selection); drag it to move it,
      also onto another track; drag its left or right edge to trim it. Moves and
      edges snap to the grid unless Cmd is held. Each drag is one undo step.
    - An audio clip's fades are dragged by the handles at its top corners, its gain by
      the decibel tag at the bottom left (up and down; a double-click puts it back to
      0 dB). The waveform shows both.
    - Click empty space to move the playhead there.
    - Drop audio files: one file onto a track goes onto that track, otherwise each
      file gets a new track; all start where they were dropped. MIDI files dropped
      become MIDI tracks there.
    - Alt+drag copies a clip. A double-click opens a MIDI clip in the piano roll; on an
      empty part of a MIDI track it makes a clip of one bar there and opens it.
    - In the automation view the clips are dimmed and the mouse edits each row's
      automation lane instead (AutomationLanes); the buses and the master get rows
      of their own.
*/
class TrackLanes final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    explicit TrackLanes(ArrangeState& sharedState);

    void setPlayhead(model::Ticks position, bool isPlaying);

    /** Tells the user about a problem (a MIDI file that could not be read). */
    std::function<void(const juce::String& title, const juce::String& message)> onProblem;

    /** The project, the view or the selection changed: paint the lanes again (a plain
        repaint() puts back the image of the last content). */
    void contentChanged();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& event, float scaleFactor) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragMove(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    enum class Zone
    {
        body,
        startEdge,
        endEdge,
        fadeIn,
        fadeOut,
        gain,
        take,
        stretch ///< the end edge with Alt: the sound stretches to where it is dragged
    };

    struct Hit
    {
        model::ObjectId clipId = 0;
        int trackIndex = 0;
        Zone zone = Zone::body;
    };

    struct Drag
    {
        Hit hit;
        model::ClipBounds original;
        model::Ticks pointerStart = 0;
        bool started = false;
        model::Ticks fadeIn = 0;
        model::Ticks fadeOut = 0;
        double gain = 1.0;
        double stretch = 1.0;
        double newStretch = 1.0; ///< applied on release: making the copy takes a while
    };

    [[nodiscard]] std::optional<Hit> clipAt(juce::Point<float> point) const;
    [[nodiscard]] int trackIndexAt(float y) const;
    [[nodiscard]] juce::Rectangle<float> clipBounds(int trackIndex, const model::Clip& clip) const;
    void drawClip(juce::Graphics& g, int trackIndex, const model::Clip& clip) const;
    void drawWaveform(juce::Graphics& g, juce::Rectangle<float> area, const model::Clip& clip,
                      const engine::io::PooledSource& source) const;
    void drawRecordings(juce::Graphics& g) const;
    /** Where the fade handles and the gain tag of an audio clip are (empty: too small). */
    [[nodiscard]] juce::Rectangle<float> fadeHandle(juce::Rectangle<float> clipArea,
                                                    const model::Clip& clip, bool atStart) const;
    [[nodiscard]] juce::Rectangle<float> gainTag(juce::Rectangle<float> clipArea) const;
    // "2/4" on a clip with takes, which opens the menu to choose one.
    [[nodiscard]] juce::Rectangle<float> takeTag(juce::Rectangle<float> clipArea) const;
    void drawTakeTag(juce::Graphics& g, juce::Rectangle<float> bounds, const model::Clip& clip,
                     const ThemedLookAndFeel::ClipStyle& style) const;
    void showTakeMenu(model::ObjectId clipId);
    void showClipMenu(model::ObjectId clipId);
    void drawFades(juce::Graphics& g, juce::Rectangle<float> bounds, const model::Clip& clip,
                   const ThemedLookAndFeel::ClipStyle& style, bool selected) const;

    [[nodiscard]] juce::Rectangle<float> rowBounds(int row) const;
    [[nodiscard]] juce::Rectangle<int> visibleArea() const;
    void paintContent(juce::Graphics& g, bool translucent) const;
    void paintOthers(juce::Graphics& g) const;
    void notePointer(juce::Point<float> position);
    void repaintPlayhead();
    void updateAnimations();

    ArrangeState& state;
    AutomationLanes automation{state};
    model::Ticks playhead = 0;
    bool playing = false;

    // The image of the lanes' content, for the visible area at the display's scale.
    juce::Image cache;
    juce::Rectangle<int> cacheArea;
    float cacheScale = 0.0f;
    bool cacheTranslucent = false;
    bool contentValid = false;

    AnimationLink backgroundLink{*this, appearance::AnimationEffect::movingBackgrounds,
                                 [this](double) { repaint(visibleArea()); }};
    AnimationLink playheadLink{*this, appearance::AnimationEffect::cursorGlow,
                               [this](double) { repaintPlayhead(); }};
    std::optional<Drag> drag;
    std::optional<juce::Rectangle<float>> dropIndicator;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrackLanes)
};

} // namespace daw::ui::desktop
