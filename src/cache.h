// A single-level, set-associative, LRU data cache sitting in front of main
// memory in the pipeline's MEM stage. It's a *blocking* cache: there is no
// support for multiple outstanding misses (no MSHRs), which matches a
// simple in-order 5-stage pipeline -- a miss just stalls everything behind
// it until the access completes. See Pipeline::tick() for how the stall is
// implemented.
#pragma once

#include <cstdint>
#include <vector>

namespace sim {

struct CacheConfig {
    bool enabled = true;
    int sizeBytes = 256;
    int assoc = 2;
    int blockSize = 16;
    int hitLatency = 1;     // cycles a hit takes in the MEM stage
    int missPenalty = 20;   // cycles a miss takes in the MEM stage
};

struct CacheStats {
    long long accesses = 0;
    long long hits = 0;
    long long misses = 0;
    double hitRate() const { return accesses ? double(hits) / double(accesses) : 0.0; }
};

class Cache {
public:
    explicit Cache(CacheConfig cfg);

    // Looks up `address`. Updates valid/tag/LRU state exactly as a real
    // access would (this is called at most once per instruction, at the
    // moment its memory access starts) and returns whether it hit.
    bool access(uint32_t address);

    int latencyFor(bool hit) const { return hit ? cfg_.hitLatency : cfg_.missPenalty; }

    const CacheConfig& config() const { return cfg_; }
    const CacheStats& stats() const { return stats_; }

private:
    struct Line {
        bool valid = false;
        uint32_t tag = 0;
        long long lastUsed = 0;
    };

    CacheConfig cfg_;
    int numSets_;
    std::vector<std::vector<Line>> sets_; // sets_[setIndex][way]
    long long logicalClock_ = 0;           // ticks up once per access, drives LRU
    CacheStats stats_;
};

} // namespace sim
