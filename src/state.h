// Shared architectural state: the register file and byte-addressable data
// memory. Both the pipelined CPU and the single-cycle reference model use
// these exact same classes, which is what makes it meaningful to compare
// their final states for a correctness check.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace sim {

constexpr int NUM_REGS = 8;

// R0 is hardwired to zero, matching the classic MIPS/RISC-V convention.
// This is convenient for the toy ISA here too: it gives every program a
// free "zero" operand (e.g. `BEQ R0, R0, offset` as an unconditional jump)
// without needing a dedicated jump instruction.
class RegisterFile {
public:
    int32_t read(int r) const {
        return r == 0 ? 0 : regs_[static_cast<size_t>(r)];
    }
    void write(int r, int32_t value) {
        if (r != 0) regs_[static_cast<size_t>(r)] = value;
    }
    const std::array<int32_t, NUM_REGS>& raw() const { return regs_; }

private:
    std::array<int32_t, NUM_REGS> regs_{};
};

// Flat byte-addressable memory, word (4-byte) accesses only. Loads/stores
// must be word-aligned -- this is a toy ISA, not a real memory system, so we
// fail loudly on misuse rather than silently masking addresses.
class Memory {
public:
    explicit Memory(size_t sizeBytes) : bytes_(sizeBytes, 0) {}

    int32_t readWord(uint32_t addr) const {
        check(addr);
        int32_t v;
        std::memcpy(&v, &bytes_[addr], sizeof(v));
        return v;
    }

    void writeWord(uint32_t addr, int32_t value) {
        check(addr);
        std::memcpy(&bytes_[addr], &value, sizeof(value));
    }

    size_t size() const { return bytes_.size(); }
    const std::vector<uint8_t>& raw() const { return bytes_; }

private:
    void check(uint32_t addr) const {
        if (addr % 4 != 0)
            throw std::runtime_error("misaligned memory access at address " + std::to_string(addr));
        if (static_cast<size_t>(addr) + 4 > bytes_.size())
            throw std::runtime_error("out-of-bounds memory access at address " + std::to_string(addr));
    }

    std::vector<uint8_t> bytes_;
};

} // namespace sim
