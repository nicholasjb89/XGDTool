#pragma once
#include <cstddef>
#include <vector>

namespace QueueSelection {
// Original row indices, in display order. The worker uses this immutable
// snapshot so filtered batch indices cannot update the wrong GUI row.
template<class Queue>
std::vector<std::size_t> checked_rows(const Queue& queue)
{
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < queue.size(); ++i)
        if (queue[i].enabled)
            result.push_back(i);
    return result;
}
} // namespace QueueSelection
