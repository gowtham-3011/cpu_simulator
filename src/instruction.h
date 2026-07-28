// The toy ISA: representation, decoded-instruction struct, and the text
// parser that turns a program file into a list of Instructions plus an
// initial architectural state (registers/memory) to load before execution.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "state.h"

namespace sim {

enum class Opcode {
    LOAD,   // LOAD  Rd, offset(Rs)         Rd <- MEM[Rs + offset]
    STORE,  // STORE Rs, offset(Rd)         MEM[Rd + offset] <- Rs
    ADD,    // ADD   Rd, Rs1, Rs2           Rd <- Rs1 + Rs2
    SUB,    // SUB   Rd, Rs1, Rs2           Rd <- Rs1 - Rs2
    AND,    // AND   Rd, Rs1, Rs2           Rd <- Rs1 & Rs2
    OR,     // OR    Rd, Rs1, Rs2           Rd <- Rs1 | Rs2
    BEQ,    // BEQ   Rs1, Rs2, offset       if (Rs1 == Rs2) PC <- PC+1+offset
    NOP
};

std::string opcodeName(Opcode op);

// A single decoded instruction. The `rs1`/`rs2`/`rd` fields have a fixed
// architectural meaning regardless of surface syntax so that hazard
// detection and forwarding logic can stay opcode-agnostic:
//   rd   = the register this instruction WRITES  (only meaningful if hasDest)
//   rs1  = the first register this instruction READS  (if usesRs1)
//   rs2  = the second register this instruction READS (if usesRs2)
// For STORE, note the *value* being stored is rs2 and the *base address*
// register is rs1 -- both are reads, neither is a write, which is exactly
// why STORE never produces a hazard for anyone downstream.
struct Instruction {
    Opcode op = Opcode::NOP;
    int rd = 0;
    int rs1 = 0;
    int rs2 = 0;
    int32_t imm = 0;       // LOAD/STORE offset, or BEQ branch offset
    int pc = -1;            // static index into the program's instruction list
    long long seq = -1;     // dynamic fetch sequence number (loops re-fetch the
                             // same static pc, so this is what the cycle-by-cycle
                             // diagram uses to give each *execution* its own row)
    std::string text = "NOP";

    bool usesRs1 = false;
    bool usesRs2 = false;
    bool hasDest = false;
    bool valid = false;     // false => this Instruction represents a pipeline bubble

    bool isLoad() const { return valid && op == Opcode::LOAD; }
    bool isStore() const { return valid && op == Opcode::STORE; }
    bool isMemOp() const { return isLoad() || isStore(); }
    bool isBranch() const { return valid && op == Opcode::BEQ; }
};

// Result of parsing a program file: the instruction stream plus whatever
// initial register/memory contents the file's `.reg`/`.mem` directives
// requested. The ISA itself has no way to load a constant into a register
// (no ADDI/LI), so these directives are the program's "data section" --
// they establish starting state, they are not instructions and don't
// consume a pc slot.
struct ParsedProgram {
    std::vector<Instruction> instrs;
    std::array<int32_t, NUM_REGS> initRegs{};
    std::vector<std::pair<uint32_t, int32_t>> initMem; // (byte address, value)
};

// Parses a program text file. Supports:
//   - '#' or ';' starting a line comment (rest of line ignored)
//   - blank lines
//   - directives  ".reg R<n> = <value>"  and  ".mem <addr> = <value>"
//   - one instruction per line, comma-separated operands, case-insensitive
//     mnemonics, e.g. "LOAD R2, 0(R1)" or "BEQ R1, R2, -3"
// Throws std::runtime_error with a line-numbered message on malformed input.
ParsedProgram parseProgram(const std::string& path);

} // namespace sim
