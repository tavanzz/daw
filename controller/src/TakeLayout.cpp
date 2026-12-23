#include "daw/controller/TakeLayout.h"

namespace daw::controller
{

TakeLayout layoutTakes(model::Ticks offset, model::Ticks recorded, model::Ticks passLength)
{
    TakeLayout result{recorded, offset, {}};
    if (passLength <= 0 || recorded <= passLength)
        return result;

    result.length = passLength;
    const auto complete = recorded / passLength;
    const auto passes = complete + (recorded % passLength >= model::ticksPerSecond / 10 ? 1 : 0);
    if (passes < 2)
        return result;

    for (model::Ticks pass = 0; pass < passes; ++pass)
        result.takes.starts.push_back(offset + pass * passLength);
    result.takes.active = static_cast<int>(complete - 1);
    result.offset = result.takes.starts[static_cast<std::size_t>(result.takes.active)];
    return result;
}

} // namespace daw::controller
