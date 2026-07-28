#include "reference.h"

namespace sim {

ReferenceResult runReference(const ParsedProgram& prog, size_t memBytes) {
    RegisterFile regs;
    Memory mem(memBytes);

    for (int r = 0; r < NUM_REGS; ++r) regs.write(r, prog.initRegs[static_cast<size_t>(r)]);
    for (const auto& [addr, val] : prog.initMem) mem.writeWord(addr, val);

    const auto& instrs = prog.instrs;
    int pc = 0;
    while (pc >= 0 && pc < static_cast<int>(instrs.size())) {
        const Instruction& in = instrs[static_cast<size_t>(pc)];
        int32_t a = in.usesRs1 ? regs.read(in.rs1) : 0;
        int32_t b = in.usesRs2 ? regs.read(in.rs2) : 0;
        int nextPc = pc + 1;

        switch (in.op) {
            case Opcode::LOAD:  regs.write(in.rd, mem.readWord(static_cast<uint32_t>(a + in.imm))); break;
            case Opcode::STORE: mem.writeWord(static_cast<uint32_t>(a + in.imm), b); break;
            case Opcode::ADD:   regs.write(in.rd, a + b); break;
            case Opcode::SUB:   regs.write(in.rd, a - b); break;
            case Opcode::AND:   regs.write(in.rd, a & b); break;
            case Opcode::OR:    regs.write(in.rd, a | b); break;
            case Opcode::BEQ:   if (a == b) nextPc = pc + 1 + in.imm; break;
            case Opcode::NOP:   break;
        }
        pc = nextPc;
    }

    return ReferenceResult{regs, std::move(mem)};
}

} // namespace sim
