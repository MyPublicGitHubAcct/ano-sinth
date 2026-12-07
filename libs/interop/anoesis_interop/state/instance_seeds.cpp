// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "instance_seeds.hpp"

#include <mutex>
#include <set>

namespace anoesis::interop
{

namespace
{

struct Registry
{
    std::mutex lock;
    std::multiset<std::uint64_t> seeds;
};

Registry& registry()
{
    static Registry r;
    return r;
}

void releaseLocked(Registry& r, std::uint64_t seed)
{
    if (const auto it = r.seeds.find(seed); it != r.seeds.end())
    {
        r.seeds.erase(it);
    }
}

} // namespace

void InstanceSeeds::hold(std::uint64_t seed)
{
    auto& r = registry();
    const std::scoped_lock held{r.lock};
    r.seeds.insert(seed);
}

void InstanceSeeds::release(std::uint64_t seed)
{
    auto& r = registry();
    const std::scoped_lock held{r.lock};
    releaseLocked(r, seed);
}

void InstanceSeeds::move(std::uint64_t from, std::uint64_t to)
{
    auto& r = registry();
    const std::scoped_lock held{r.lock};
    releaseLocked(r, from);
    r.seeds.insert(to);
}

bool InstanceSeeds::isHeld(std::uint64_t seed)
{
    auto& r = registry();
    const std::scoped_lock held{r.lock};
    return r.seeds.contains(seed);
}

} // namespace anoesis::interop
