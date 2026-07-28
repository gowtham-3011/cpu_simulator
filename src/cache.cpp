#include "cache.h"

#include <stdexcept>

namespace sim {

Cache::Cache(CacheConfig cfg) : cfg_(cfg) {
    if (!cfg_.enabled) {
        numSets_ = 0;
        return;
    }
    if (cfg_.sizeBytes <= 0 || cfg_.assoc <= 0 || cfg_.blockSize <= 0)
        throw std::runtime_error("cache size, associativity, and block size must all be positive");
    if (cfg_.sizeBytes % (cfg_.assoc * cfg_.blockSize) != 0)
        throw std::runtime_error("cache size must be a multiple of (associativity * block size)");

    numSets_ = cfg_.sizeBytes / (cfg_.assoc * cfg_.blockSize);
    sets_.assign(static_cast<size_t>(numSets_), std::vector<Line>(static_cast<size_t>(cfg_.assoc)));
}

bool Cache::access(uint32_t address) {
    ++stats_.accesses;
    ++logicalClock_;

    uint32_t blockIndex = address / static_cast<uint32_t>(cfg_.blockSize);
    uint32_t setIndex = blockIndex % static_cast<uint32_t>(numSets_);
    uint32_t tag = blockIndex / static_cast<uint32_t>(numSets_);

    auto& ways = sets_[setIndex];

    for (auto& line : ways) {
        if (line.valid && line.tag == tag) {
            line.lastUsed = logicalClock_;
            ++stats_.hits;
            return true;
        }
    }

    // Miss: pick a victim -- first any invalid (empty) way, else the least
    // recently used one -- and install the new block.
    size_t victim = 0;
    bool foundEmpty = false;
    for (size_t i = 0; i < ways.size(); ++i) {
        if (!ways[i].valid) { victim = i; foundEmpty = true; break; }
    }
    if (!foundEmpty) {
        long long oldest = ways[0].lastUsed;
        victim = 0;
        for (size_t i = 1; i < ways.size(); ++i) {
            if (ways[i].lastUsed < oldest) { oldest = ways[i].lastUsed; victim = i; }
        }
    }
    ways[victim] = Line{true, tag, logicalClock_};
    ++stats_.misses;
    return false;
}

} // namespace sim
