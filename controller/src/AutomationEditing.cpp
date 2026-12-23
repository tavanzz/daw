#include "daw/controller/AutomationEditing.h"

#include "daw/engine/AutomationCurve.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace daw::controller
{

engine::AutomationCurve automationCurveInTicks(const model::AutomationLane& lane)
{
    // Ticks instead of samples: the same shape between the same points.
    std::vector<engine::AutomationPoint> points;
    for (int i = 0; i < lane.getNumPoints(); ++i)
    {
        const auto point = lane.getPoint(i);
        points.push_back({point.position, static_cast<float>(point.value),
                          static_cast<float>(point.curve)});
    }
    return engine::AutomationCurve(std::move(points));
}

std::optional<double> automationValueAt(const model::AutomationLane& lane, model::Ticks position)
{
    if (lane.getNumPoints() == 0)
        return std::nullopt;
    return automationCurveInTicks(lane).valueAt(position);
}

int findAutomationPoint(const model::AutomationLane& lane, model::Ticks position, double value,
                        model::Ticks positionTolerance, double valueTolerance)
{
    int best = -1;
    model::Ticks bestDistance = 0;
    for (int i = 0; i < lane.getNumPoints(); ++i)
    {
        const auto point = lane.getPoint(i);
        const auto distance = std::abs(point.position - position);
        if (distance <= positionTolerance && std::abs(point.value - value) <= valueTolerance &&
            (best < 0 || distance < bestDistance))
        {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

int automationSegmentAt(const model::AutomationLane& lane, model::Ticks position)
{
    for (int i = 0; i + 1 < lane.getNumPoints(); ++i)
        if (lane.getPoint(i).position <= position && position < lane.getPoint(i + 1).position)
            return i;
    return -1;
}

double bendForDrag(double startBend, double fromValue, double toValue, double delta)
{
    // A positive bend sags (slow first, then fast). For a rising segment, dragging
    // down sags it; for a falling one, dragging up does: the sign follows the slope.
    const double direction = toValue >= fromValue ? -1.0 : 1.0;
    return std::clamp(startBend + direction * 2.0 * delta, -1.0, 1.0);
}

namespace
{

// Douglas-Peucker on the values: which points of a written stretch carry its shape.
std::vector<model::AutomationPointData> thinned(const std::vector<model::AutomationPointData>& points)
{
    if (points.size() < 3)
        return points;

    std::vector<bool> kept(points.size(), false);
    kept.front() = kept.back() = true;
    std::vector<std::pair<std::size_t, std::size_t>> spans{{0, points.size() - 1}};
    while (!spans.empty())
    {
        const auto [first, last] = spans.back();
        spans.pop_back();
        const auto& a = points[first];
        const auto& b = points[last];
        const auto length = static_cast<double>(b.position - a.position);

        double worst = writeTolerance;
        std::size_t at = first;
        for (auto i = first + 1; i < last; ++i)
        {
            const double along = length > 0.0 ? static_cast<double>(points[i].position - a.position) / length : 0.0;
            const double distance = std::abs(points[i].value - (a.value + (b.value - a.value) * along));
            if (distance > worst)
            {
                worst = distance;
                at = i;
            }
        }
        if (at != first)
        {
            kept[at] = true;
            spans.emplace_back(first, at);
            spans.emplace_back(at, last);
        }
    }

    std::vector<model::AutomationPointData> result;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (kept[i])
            result.push_back(points[i]);
    return result;
}

} // namespace

std::vector<model::AutomationPointData> writtenPass(const model::AutomationLane& lane,
                                                    std::span<const WrittenSample> samples,
                                                    model::Ticks end, double fallback)
{
    std::vector<model::AutomationPointData> result;
    if (samples.empty())
    {
        for (int i = 0; i < lane.getNumPoints(); ++i)
            result.push_back(lane.getPoint(i));
        return result;
    }

    const auto start = samples.front().position;
    end = std::max(end, samples.back().position);
    const auto back = end + writeReturnTime;
    const double before = automationValueAt(lane, start).value_or(fallback);
    const double after = automationValueAt(lane, back).value_or(fallback);

    std::vector<model::AutomationPointData> written;
    const auto add = [&written](model::Ticks position, double value) {
        // One point per position: the last value wins.
        if (!written.empty() && written.back().position >= position)
            written.back().value = value;
        else
            written.push_back({position, value, 0.0});
    };
    for (const auto& sample : samples)
    {
        if (!written.empty() && sample.position - written.back().position > writeHoldGap)
            add(sample.position - writeHoldGap, written.back().value);
        add(sample.position, sample.value);
    }
    add(end, written.back().value);
    written = thinned(written);

    for (int i = 0; i < lane.getNumPoints(); ++i)
        if (const auto point = lane.getPoint(i); point.position < start)
            result.push_back(point);
    // Where the curve was until here, then a step to the hand.
    if (std::abs(before - written.front().value) > 0.0)
        result.push_back({start, before, 0.0});
    result.insert(result.end(), written.begin(), written.end());
    result.push_back({back, after, 0.0});
    for (int i = 0; i < lane.getNumPoints(); ++i)
        if (const auto point = lane.getPoint(i); point.position > back)
            result.push_back(point);
    return result;
}

} // namespace daw::controller
