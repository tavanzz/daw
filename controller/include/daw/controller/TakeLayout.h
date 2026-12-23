#pragma once

#include "daw/model/Clip.h"

namespace daw::controller
{

/** The clip a recording that went round a loop becomes. */
struct TakeLayout
{
    model::Ticks length = 0; ///< of the clip
    model::Ticks offset = 0; ///< into what was recorded
    model::ClipTakes takes;  ///< no starts: an ordinary clip
};

/**
    offset is where the first pass begins in what was recorded, recorded how much was
    recorded from there on, passLength a pass of the loop (0: it did not loop). Stopped in
    the first pass it is an ordinary clip; otherwise the clip is a pass long, every pass
    is a take (a last partial one too, unless shorter than a tenth of a second) and the
    last complete one plays.
*/
[[nodiscard]] TakeLayout layoutTakes(model::Ticks offset, model::Ticks recorded, model::Ticks passLength);

} // namespace daw::controller
