// The 5-stage pipeline: IF, ID, EX, MEM, WB, with pipeline registers
// IF/ID, ID/EX, EX/MEM, MEM/WB between them. See pipeline.cpp for the
// cycle-by-cycle logic; this header just lays out the state.
#pragma once

#include <iosfwd>
#include <map>
#include <string>
#include <vector>

#include "cache.h"
#include "instruction.h"
#include "state.h"

namespace sim {

constexpr size_t DATA_MEM_BYTES = 4096;

struct PipelineConfig {
    bool forwardingEnabled = true;
    // false = the "naive" baseline from the build plan: no stalling, no
    // forwarding, hazards simply produce wrong answers. Branch misprediction
    // flushing is a separate, always-on mechanism (see pipeline.cpp) since
    // it is a structural requirement, not a hazard-avoidance optimization.
    bool hazardDetectionEnabled = true;
    long long maxCycles = 200000;
};

// One pipeline register per stage boundary. `instr` rides along even when
// `valid` is false purely so the cycle-trace printer has something to look
// at; logic must always gate on `valid` (or `instr.valid`, equivalently).
struct IFID { bool valid = false; Instruction instr; };
struct IDEX { bool valid = false; Instruction instr; int32_t rs1Val = 0, rs2Val = 0; };
struct EXMEM { bool valid = false; Instruction instr; int32_t aluResult = 0; int32_t storeVal = 0; };
struct MEMWB { bool valid = false; Instruction instr; int32_t result = 0; };

struct PipelineStats {
    long long totalCycles = 0;
    long long instructionsCompleted = 0;
    long long loadUseStallCycles = 0;   // load immediately followed by a dependent instr
    long long rawHazardStallCycles = 0; // extra stalls only seen with forwarding disabled
    long long controlHazardStallCycles = 0; // cycles lost to branch-mispredict flushes
    long long branchMispredictions = 0;
    long long cacheStallCycles = 0;     // cycles beyond the baseline hit latency, due to misses
    long long cacheAccesses = 0, cacheHits = 0, cacheMisses = 0;

    double ipc() const { return totalCycles ? double(instructionsCompleted) / double(totalCycles) : 0.0; }
    long long totalStallCycles() const {
        return loadUseStallCycles + rawHazardStallCycles + controlHazardStallCycles + cacheStallCycles;
    }
};

struct EventLogEntry { long long cycle; std::string message; };

// One row of the cycle-by-cycle diagram: which stage (if any) a given
// dynamic instruction occupied on each cycle.
struct InstrTraceRow {
    long long seq = 0;
    std::string text;
    std::map<long long, std::string> stageByCycle;
};

class Pipeline {
public:
    Pipeline(ParsedProgram program, CacheConfig cacheCfg, PipelineConfig cfg);

    void run();

    const PipelineStats& stats() const { return stats_; }
    const Cache& cache() const { return cache_; }
    const RegisterFile& registers() const { return regs_; }
    const Memory& memory() const { return mem_; }

    void printTrace(std::ostream& os, int columnsPerBlock = 20) const;
    void printEvents(std::ostream& os) const;

private:
    void tick();
    bool isDrained() const;

    // Forwards a register operand from EX/MEM or MEM/WB if a fresher value
    // than the one read from the register file in ID is available. Returns
    // `rawVal` unchanged if forwarding is disabled, the register isn't
    // actually used by this instruction, or it's R0 (always zero).
    int32_t forwardValue(int reg, bool used, int32_t rawVal) const;

    EXMEM runEX(const IDEX& stage, bool& branchFlush, int& branchTarget);
    IDEX runID(const IFID& stage, bool branchFlush, bool& stallOut);
    IFID runIF(bool branchFlush, int branchTarget, bool stall, int& pcNext);

    void recordStage(const Instruction& instr, const std::string& label);
    void registerTraceRow(const Instruction& instr);
    void logEvent(const std::string& msg);

    std::vector<Instruction> program_;
    PipelineConfig cfg_;

    RegisterFile regs_;
    Memory mem_;
    Cache cache_;
    bool cacheEnabled_;

    int pc_ = 0;
    long long fetchSeq_ = 0;
    long long cycle_ = 0;

    IFID ifid_;
    IDEX idex_;
    EXMEM exmem_;
    MEMWB memwb_;

    int memStallCyclesLeft_ = 0;   // >0 while MEM is still servicing exmem_'s access
    int32_t pendingMemResult_ = 0; // result computed when the access started, delivered on completion

    PipelineStats stats_;
    std::vector<EventLogEntry> events_;
    std::vector<InstrTraceRow> traces_; // indexed by seq-1
};

} // namespace sim
