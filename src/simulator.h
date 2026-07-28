// Top-level driver: loads a program, builds the pipeline (and, unless
// suppressed, a single-cycle reference model), runs it, and prints the
// cycle-by-cycle diagram, event log, and summary report.
#pragma once

#include <string>

#include "cache.h"
#include "pipeline.h"

namespace sim {

struct SimOptions {
    std::string programPath;
    CacheConfig cache;
    PipelineConfig pipeline;
    bool quiet = false;     // suppress the cycle-by-cycle diagram
    bool noVerify = false;  // skip the single-cycle reference correctness check
};

// Returns a process exit code (0 on success).
int runSimulator(const SimOptions& opts);

} // namespace sim
