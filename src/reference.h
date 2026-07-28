// A deliberately dumb single-cycle interpreter: fetch-decode-execute one
// instruction fully before starting the next, no pipelining, no cache
// timing. It exists purely as a golden model -- whatever the pipelined
// simulator's final register/memory state is, it must match what this
// straight-line interpreter produces, for every hazard/forwarding/cache
// configuration. That equivalence is the correctness check.
#pragma once

#include "instruction.h"
#include "state.h"

namespace sim {

struct ReferenceResult {
    RegisterFile regs;
    Memory mem;
};

ReferenceResult runReference(const ParsedProgram& prog, size_t memBytes);

} // namespace sim
