#pragma once

#include "daw/engine/AutomationCurve.h"
#include "daw/model/Automation.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace daw::controller
{

/** The lane as the engine's curve, with positions in ticks: for drawing it, value
    by value, exactly as it plays. */
[[nodiscard]] engine::AutomationCurve automationCurveInTicks(const model::AutomationLane& lane);

/** The lane's value (normalised) at a position, as the engine plays it: the same
    curve, in ticks. Nothing for a lane without points. */
[[nodiscard]] std::optional<double> automationValueAt(const model::AutomationLane& lane,
                                                      model::Ticks position);

/** The point within the tolerances of (position, value), the nearest in time;
    -1 if none. */
[[nodiscard]] int findAutomationPoint(const model::AutomationLane& lane, model::Ticks position,
                                      double value, model::Ticks positionTolerance,
                                      double valueTolerance);

/** The segment a position falls in (the index of its first point); -1 before the
    first point or from the last on. */
[[nodiscard]] int automationSegmentAt(const model::AutomationLane& lane, model::Ticks position);

/** Bending a segment by dragging its middle: the bend after a vertical drag of
    delta (normalised value, up positive) from startBend. Dragging towards the
    straight line's other side bends it that way, whichever way the segment goes. */
[[nodiscard]] double bendForDrag(double startBend, double fromValue, double toValue,
                                 double delta);

/** Whether moving a control while the song plays writes its automation: not at all,
    until it is let go (touch), or on until the transport stops (latch). */
enum class AutomationWrite : std::uint8_t
{
    off,
    touch,
    latch
};

/** One value a hand gave a target while the song played. */
struct WrittenSample
{
    model::Ticks position = 0;
    double value = 0.0; ///< normalised
};

/** A gap between two changes longer than this is a hand that stayed still. */
inline constexpr model::Ticks writeHoldGap = model::ticksPerSecond / 20;
/** How long after a pass the curve is back at what it was. */
inline constexpr model::Ticks writeReturnTime = model::ticksPerSecond / 50;
/** Points closer to the line through their neighbours than this are left out. */
inline constexpr double writeTolerance = 0.005;

/**
    The points of a lane after a pass wrote samples (in order, at least one) until end.
    The pass replaces what lay from its first sample to end; the curve before and after
    stays as it was (without points, at fallback, the target's own value). A still hand
    holds its value, and the written points are thinned.
*/
[[nodiscard]] std::vector<model::AutomationPointData>
writtenPass(const model::AutomationLane& lane, std::span<const WrittenSample> samples,
            model::Ticks end, double fallback);

} // namespace daw::controller
