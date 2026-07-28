#include "pipeline.h"

#include <algorithm>
#include <iomanip>
#include <ostream>

namespace sim {

Pipeline::Pipeline(ParsedProgram program, CacheConfig cacheCfg, PipelineConfig cfg)
    : program_(std::move(program.instrs)),
      cfg_(cfg),
      mem_(DATA_MEM_BYTES),
      cache_(cacheCfg),
      cacheEnabled_(cacheCfg.enabled) {
    for (int r = 0; r < NUM_REGS; ++r) regs_.write(r, program.initRegs[static_cast<size_t>(r)]);
    for (const auto& [addr, val] : program.initMem) mem_.writeWord(addr, val);
}

// ---------------------------------------------------------------------
// One clock cycle. Stages are processed WB -> MEM -> EX -> ID -> IF, i.e.
// in reverse pipeline order, so that each stage reads pipeline-register
// state left over from *last* cycle before anything this cycle overwrites
// it. All four pipeline registers are only committed at the very end of
// the function -- everything above computes "next" values from "current"
// ones, exactly like real pipeline-register hardware latching on one
// clock edge.
// ---------------------------------------------------------------------
void Pipeline::tick() {
    ++cycle_;

    // ---------------- WB ----------------
    // Writes land in the "first half" of the cycle so ID's register-file
    // read later this same cycle already sees them -- the standard
    // write-first-half/read-second-half convention. It removes the need for
    // a dedicated WB->ID forwarding path: by the time a producer reaches
    // WB, a consumer in ID this same cycle already gets the fresh value
    // straight from the register file.
    if (memwb_.valid) {
        if (memwb_.instr.hasDest && memwb_.instr.rd != 0)
            regs_.write(memwb_.instr.rd, memwb_.result);
        ++stats_.instructionsCompleted;
        recordStage(memwb_.instr, "WB");
    }

    // ---------------- MEM ----------------
    MEMWB memwbNext{};
    bool memBlocked = false;

    if (memStallCyclesLeft_ > 0) {
        // A multi-cycle cache miss started on an earlier cycle is still in
        // flight; the instruction hasn't moved out of EX/MEM yet.
        --memStallCyclesLeft_;
        recordStage(exmem_.instr, "ME");
        if (memStallCyclesLeft_ == 0) {
            memwbNext.valid = true;
            memwbNext.instr = exmem_.instr;
            memwbNext.result = pendingMemResult_;
        } else {
            memBlocked = true;
            ++stats_.cacheStallCycles;
        }
    } else if (exmem_.valid && exmem_.instr.isMemOp()) {
        uint32_t addr = static_cast<uint32_t>(exmem_.aluResult);
        bool hit = true;
        int latency = 1;
        if (cacheEnabled_) {
            hit = cache_.access(addr);
            latency = cache_.latencyFor(hit);
        }
        // The access itself (and any cache state update) happens now, on
        // the cycle it starts; only *delivery* of the result is delayed
        // when the access takes more than one cycle.
        int32_t result = 0;
        if (exmem_.instr.isLoad()) result = mem_.readWord(addr);
        if (exmem_.instr.isStore()) mem_.writeWord(addr, exmem_.storeVal);

        recordStage(exmem_.instr, "ME");
        if (latency <= 1) {
            memwbNext.valid = true;
            memwbNext.instr = exmem_.instr;
            memwbNext.result = result;
        } else {
            memStallCyclesLeft_ = latency - 1;
            pendingMemResult_ = result;
            memBlocked = true;
            ++stats_.cacheStallCycles;
            logEvent(std::string("cache ") + (hit ? "hit but high hit-latency" : "MISS") + " on " +
                     exmem_.instr.text + " (addr=" + std::to_string(addr) + ") -- stalling " +
                     std::to_string(latency - 1) + " more cycle(s)");
        }
    } else if (exmem_.valid) {
        // Not a memory instruction: the ALU result just passes through.
        memwbNext.valid = true;
        memwbNext.instr = exmem_.instr;
        memwbNext.result = exmem_.aluResult;
        recordStage(exmem_.instr, "ME");
    }

    EXMEM exmemNext{};
    IDEX idexNext{};
    IFID ifidNext{};
    int pcNext = pc_;

    if (memBlocked) {
        // Blocking cache: only one memory access may be outstanding, so
        // everything ahead of MEM (EX, ID, IF, and the PC) freezes until it
        // completes. This is a structural hazard, distinct from the data
        // and control hazards handled below.
        exmemNext = exmem_;
        idexNext = idex_;
        ifidNext = ifid_;
        pcNext = pc_;
    } else {
        bool branchFlush = false;
        int branchTarget = 0;
        exmemNext = runEX(idex_, branchFlush, branchTarget);

        bool loadUseStall = false;
        idexNext = runID(ifid_, branchFlush, loadUseStall);

        ifidNext = runIF(branchFlush, branchTarget, loadUseStall, pcNext);
    }

    ifid_ = ifidNext;
    idex_ = idexNext;
    exmem_ = exmemNext;
    memwb_ = memwbNext;
    pc_ = pcNext;
}

int32_t Pipeline::forwardValue(int reg, bool used, int32_t rawVal) const {
    if (!used || reg == 0 || !cfg_.forwardingEnabled) return rawVal;

    // EX/MEM holds the instruction directly ahead of us (one stage closer
    // to retiring), so its value -- if available -- is the freshest. A LOAD
    // sitting in EX/MEM has computed its *address* but not fetched its
    // *data* yet (that happens in MEM, this same cycle), so we deliberately
    // do not forward from it here. That case is instead caught earlier, in
    // ID, as the load-use stall: forwarding cannot supply a value that
    // doesn't exist yet.
    if (exmem_.valid && exmem_.instr.hasDest && exmem_.instr.rd == reg && !exmem_.instr.isLoad()) {
        return exmem_.aluResult;
    }
    // Otherwise MEM/WB (two stages ahead) may have it.
    if (memwb_.valid && memwb_.instr.hasDest && memwb_.instr.rd == reg) {
        return memwb_.result;
    }
    return rawVal;
}

EXMEM Pipeline::runEX(const IDEX& st, bool& branchFlush, int& branchTarget) {
    branchFlush = false;
    branchTarget = 0;
    if (!st.valid) return EXMEM{};

    const Instruction& in = st.instr;
    int32_t rs1 = forwardValue(in.rs1, in.usesRs1, st.rs1Val);
    int32_t rs2 = forwardValue(in.rs2, in.usesRs2, st.rs2Val);

    EXMEM out;
    out.valid = true;
    out.instr = in;

    switch (in.op) {
        case Opcode::LOAD:
        case Opcode::STORE:
            out.aluResult = rs1 + in.imm; // effective address
            out.storeVal = rs2;           // value to store (STORE only)
            break;
        case Opcode::ADD: out.aluResult = rs1 + rs2; break;
        case Opcode::SUB: out.aluResult = rs1 - rs2; break;
        case Opcode::AND: out.aluResult = rs1 & rs2; break;
        case Opcode::OR:  out.aluResult = rs1 | rs2; break;
        case Opcode::BEQ: {
            // We statically predict not-taken (keep fetching sequentially)
            // and resolve the real outcome here in EX. If we predicted
            // wrong, the instructions fetched during the two cycles after
            // the branch (one that reached ID, one still in IF) are on the
            // wrong path and must be squashed -- that's the 2-cycle
            // misprediction penalty of resolving in EX rather than earlier.
            if (rs1 == rs2) {
                branchFlush = true;
                branchTarget = in.pc + 1 + in.imm;
                ++stats_.branchMispredictions;
                stats_.controlHazardStallCycles += 2;
                logEvent("branch TAKEN (mispredicted, assumed not-taken): " + in.text +
                         " -> redirecting fetch to instruction index " + std::to_string(branchTarget));
            }
            out.aluResult = 0;
            break;
        }
        case Opcode::NOP:
            out.aluResult = 0;
            break;
    }
    recordStage(in, "EX");
    return out;
}

IDEX Pipeline::runID(const IFID& stage, bool branchFlush, bool& stallOut) {
    stallOut = false;
    if (branchFlush) {
        // The instruction sitting in ID (if any) was fetched under the
        // not-taken assumption and is on the wrong path -- squash it
        // unconditionally. This takes priority over any data hazard it
        // might also have, since it's being thrown away either way.
        if (stage.valid) recordStage(stage.instr, "ID");
        return IDEX{};
    }
    if (!stage.valid) return IDEX{};

    const Instruction& in = stage.instr;

    // Does the instruction currently in EX (idex_) or MEM (exmem_) produce
    // a register this instruction needs? These are the only two "in
    // flight, not yet in the register file" producers -- anything in
    // MEM/WB is already visible via the same-cycle WB bypass above.
    bool hazardIdEx = idex_.valid && idex_.instr.hasDest && idex_.instr.rd != 0 &&
        ((in.usesRs1 && in.rs1 == idex_.instr.rd) || (in.usesRs2 && in.rs2 == idex_.instr.rd));
    bool hazardExMem = exmem_.valid && exmem_.instr.hasDest && exmem_.instr.rd != 0 &&
        ((in.usesRs1 && in.rs1 == exmem_.instr.rd) || (in.usesRs2 && in.rs2 == exmem_.instr.rd));

    if (!cfg_.hazardDetectionEnabled) {
        // Naive baseline (--no-hazard-detection): do nothing. Stale values
        // read from the register file below will flow through to EX,
        // producing wrong results whenever hazardIdEx/hazardExMem is true.
        // That wrong answer is the entire point of this mode -- it's the
        // "why do we need hazard handling at all" demonstration.
    } else if (!cfg_.forwardingEnabled) {
        // Stall-only mode: with no EX-stage bypass mux, *any* pending
        // producer -- load or not -- must reach WB (and get same-cycle
        // bypassed into the register file) before we can safely read it.
        if (hazardIdEx || hazardExMem) {
            stallOut = true;
            bool isLoadUsePattern = hazardIdEx && idex_.instr.isLoad();
            if (isLoadUsePattern) ++stats_.loadUseStallCycles;
            else ++stats_.rawHazardStallCycles;
            logEvent("stall (forwarding disabled): " + in.text + " waits on " +
                     (hazardIdEx ? idex_.instr.text : exmem_.instr.text));
            recordStage(in, "ID");
            return IDEX{};
        }
    } else {
        // Forwarding is on: EX/MEM->EX and MEM/WB->EX bypasses resolve
        // every RAW hazard except one. A LOAD's data isn't known until MEM
        // completes -- one stage later than an ALU op's EX result -- so if
        // the very next instruction needs it, forwarding has nothing to
        // give yet. That's the load-use hazard, and it needs exactly one
        // bubble regardless of forwarding.
        if (hazardIdEx && idex_.instr.isLoad()) {
            stallOut = true;
            ++stats_.loadUseStallCycles;
            logEvent("load-use stall: " + in.text + " depends on " + idex_.instr.text);
            recordStage(in, "ID");
            return IDEX{};
        }
    }

    IDEX out;
    out.valid = true;
    out.instr = in;
    out.rs1Val = in.usesRs1 ? regs_.read(in.rs1) : 0;
    out.rs2Val = in.usesRs2 ? regs_.read(in.rs2) : 0;
    recordStage(in, "ID");
    return out;
}

IFID Pipeline::runIF(bool branchFlush, int branchTarget, bool stall, int& pcNext) {
    if (stall) {
        // Load-use bubble: keep the same not-yet-decoded instruction
        // waiting in IF/ID and don't fetch anything new or advance the PC.
        pcNext = pc_;
        return ifid_;
    }

    IFID out{};
    if (pc_ >= 0 && pc_ < static_cast<int>(program_.size())) {
        out.valid = true;
        out.instr = program_[static_cast<size_t>(pc_)];
        out.instr.seq = ++fetchSeq_;
        registerTraceRow(out.instr);
        recordStage(out.instr, "IF");
    }

    pcNext = branchFlush ? branchTarget : pc_ + 1;

    if (branchFlush) {
        // Whatever was just fetched this cycle used the stale (not-taken)
        // PC and is on the wrong path -- discard it. The correct-path
        // instruction is fetched starting next cycle, from branchTarget.
        return IFID{};
    }
    return out;
}

void Pipeline::recordStage(const Instruction& instr, const std::string& label) {
    if (!instr.valid || instr.seq <= 0) return;
    size_t idx = static_cast<size_t>(instr.seq - 1);
    if (idx < traces_.size()) traces_[idx].stageByCycle[cycle_] = label;
}

void Pipeline::registerTraceRow(const Instruction& instr) {
    InstrTraceRow row;
    row.seq = instr.seq;
    row.text = "I" + std::to_string(instr.seq) + ": " + instr.text;
    traces_.push_back(std::move(row));
}

void Pipeline::logEvent(const std::string& msg) {
    events_.push_back(EventLogEntry{cycle_, msg});
}

bool Pipeline::isDrained() const {
    return pc_ >= static_cast<int>(program_.size()) &&
           !ifid_.valid && !idex_.valid && !exmem_.valid && !memwb_.valid &&
           memStallCyclesLeft_ == 0;
}

void Pipeline::run() {
    while (cycle_ < cfg_.maxCycles) {
        if (isDrained()) break;
        tick();
    }
    stats_.totalCycles = cycle_;
    stats_.cacheAccesses = cache_.stats().accesses;
    stats_.cacheHits = cache_.stats().hits;
    stats_.cacheMisses = cache_.stats().misses;
}

void Pipeline::printEvents(std::ostream& os) const {
    os << "\n--- Pipeline Events (stalls, flushes, cache misses) ---\n";
    if (events_.empty()) {
        os << "(none)\n";
        return;
    }
    for (const auto& e : events_) {
        os << "Cycle " << std::setw(4) << e.cycle << ": " << e.message << "\n";
    }
}

void Pipeline::printTrace(std::ostream& os, int columnsPerBlock) const {
    os << "\n--- Cycle-by-Cycle Pipeline Diagram ---\n";
    if (traces_.empty() || stats_.totalCycles == 0) {
        os << "(no instructions executed)\n";
        return;
    }

    size_t labelWidth = 6;
    for (const auto& row : traces_) labelWidth = std::max(labelWidth, row.text.size());
    labelWidth = std::min(labelWidth, size_t(40));

    for (long long blockStart = 1; blockStart <= stats_.totalCycles; blockStart += columnsPerBlock) {
        long long blockEnd = std::min<long long>(blockStart + columnsPerBlock - 1, stats_.totalCycles);

        os << std::left << std::setw(static_cast<int>(labelWidth)) << "Instr" << " | ";
        for (long long c = blockStart; c <= blockEnd; ++c) os << std::right << std::setw(4) << c;
        os << "\n";
        os << std::string(labelWidth, '-') << "-+-"
           << std::string(static_cast<size_t>(blockEnd - blockStart + 1) * 4, '-') << "\n";

        for (const auto& row : traces_) {
            bool anyInBlock = false;
            for (long long c = blockStart; c <= blockEnd && !anyInBlock; ++c)
                anyInBlock = row.stageByCycle.count(c) > 0;
            if (!anyInBlock) continue;

            std::string label = row.text.size() > labelWidth ? row.text.substr(0, labelWidth - 3) + "..." : row.text;
            os << std::left << std::setw(static_cast<int>(labelWidth)) << label << " | ";
            for (long long c = blockStart; c <= blockEnd; ++c) {
                auto it = row.stageByCycle.find(c);
                os << std::right << std::setw(4) << (it == row.stageByCycle.end() ? "" : it->second);
            }
            os << "\n";
        }
        os << "\n";
    }
}

} // namespace sim
