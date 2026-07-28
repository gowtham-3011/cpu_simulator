#include "simulator.h"

#include <iomanip>
#include <iostream>

#include "instruction.h"
#include "reference.h"

namespace sim {
namespace {

void printConfig(std::ostream& os, const SimOptions& opts, size_t instrCount) {
    os << "Program: " << opts.programPath << " (" << instrCount << " static instructions)\n";
    os << "Cache:   ";
    if (!opts.cache.enabled) {
        os << "disabled (perfect 1-cycle memory)\n";
    } else {
        os << opts.cache.sizeBytes << "B, " << opts.cache.assoc << "-way set-associative, "
           << opts.cache.blockSize << "B blocks, LRU, hit=" << opts.cache.hitLatency
           << " cyc / miss=" << opts.cache.missPenalty << " cyc\n";
    }
    os << "Hazards: ";
    if (!opts.pipeline.hazardDetectionEnabled)
        os << "NONE (naive baseline -- wrong results are expected)\n";
    else if (!opts.pipeline.forwardingEnabled)
        os << "stall-only (forwarding disabled)\n";
    else
        os << "forwarding enabled (load-use hazard still stalls 1 cycle)\n";
}

void printSummary(std::ostream& os, const PipelineStats& s, const Cache& cache) {
    os << "\n--- Summary ---\n";
    os << "Total cycles:              " << s.totalCycles << "\n";
    os << "Instructions completed:    " << s.instructionsCompleted << "\n";
    os << "IPC:                       " << std::fixed << std::setprecision(3) << s.ipc() << "\n";
    os << "Stall cycles by cause:\n";
    os << "  load-use hazard:         " << s.loadUseStallCycles << "\n";
    os << "  RAW hazard (no-forward): " << s.rawHazardStallCycles << "\n";
    os << "  control hazard (branch): " << s.controlHazardStallCycles
       << "  (" << s.branchMispredictions << " mispredicted)\n";
    os << "  cache miss:              " << s.cacheStallCycles << "\n";
    os << "  total:                   " << s.totalStallCycles() << "\n";
    if (cache.config().enabled) {
        os << "Cache:                     " << s.cacheAccesses << " accesses, " << s.cacheHits
           << " hits, " << s.cacheMisses << " misses, hit rate = " << std::fixed
           << std::setprecision(1) << (cache.stats().hitRate() * 100.0) << "%\n";
    }
}

} // namespace

int runSimulator(const SimOptions& opts) {
    ParsedProgram prog;
    try {
        prog = parseProgram(opts.programPath);
    } catch (const std::exception& e) {
        std::cerr << "Error parsing " << opts.programPath << ": " << e.what() << "\n";
        return 1;
    }

    printConfig(std::cout, opts, prog.instrs.size());

    try {
        Pipeline pipe(prog, opts.cache, opts.pipeline);
        pipe.run();

        if (!opts.quiet) pipe.printTrace(std::cout);
        pipe.printEvents(std::cout);
        printSummary(std::cout, pipe.stats(), pipe.cache());

        if (!opts.noVerify) {
            ReferenceResult ref = runReference(prog, DATA_MEM_BYTES);
            bool regsMatch = pipe.registers().raw() == ref.regs.raw();
            bool memMatch = pipe.memory().raw() == ref.mem.raw();

            std::cout << "\n--- Correctness Check (vs. single-cycle reference model) ---\n";
            if (regsMatch && memMatch) {
                std::cout << "PASS -- final register file and memory match the reference model.\n";
            } else {
                std::cout << "FAIL -- pipelined final state diverges from the reference model.\n";
                if (!opts.pipeline.hazardDetectionEnabled) {
                    std::cout << "(expected: --no-hazard-detection is the naive baseline that\n"
                                 " demonstrates why hazard handling is necessary in the first place.)\n";
                }
                if (!regsMatch) {
                    std::cout << "  Register    pipelined    reference\n";
                    for (int r = 0; r < NUM_REGS; ++r) {
                        int32_t pv = pipe.registers().read(r);
                        int32_t rv = ref.regs.read(r);
                        std::cout << "  R" << r << "          " << std::setw(10) << pv << "   " << std::setw(10)
                                  << rv << (pv != rv ? "  <-- MISMATCH" : "") << "\n";
                    }
                }
                if (!memMatch) {
                    std::cout << "  (final memory contents also differ)\n";
                }
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "Simulation error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}

} // namespace sim
