#include "instruction.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace sim {

std::string opcodeName(Opcode op) {
    switch (op) {
        case Opcode::LOAD:  return "LOAD";
        case Opcode::STORE: return "STORE";
        case Opcode::ADD:   return "ADD";
        case Opcode::SUB:   return "SUB";
        case Opcode::AND:   return "AND";
        case Opcode::OR:    return "OR";
        case Opcode::BEQ:   return "BEQ";
        case Opcode::NOP:   return "NOP";
    }
    return "?";
}

namespace {

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string stripComment(const std::string& s) {
    size_t cut = s.find_first_of("#;");
    return cut == std::string::npos ? s : s.substr(0, cut);
}

std::string toUpper(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::toupper(c); });
    return out;
}

// Splits on whitespace after normalizing ',', '(', ')' to spaces, so
// "LOAD R1, 0(R2)" and "LOAD R1 0 R2" tokenize identically.
std::vector<std::string> tokenize(const std::string& line) {
    std::string normalized = line;
    for (char& c : normalized) {
        if (c == ',' || c == '(' || c == ')') c = ' ';
    }
    std::istringstream iss(normalized);
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) tokens.push_back(tok);
    return tokens;
}

[[noreturn]] void fail(int lineNo, const std::string& msg) {
    throw std::runtime_error("line " + std::to_string(lineNo) + ": " + msg);
}

int parseReg(const std::string& tok, int lineNo) {
    if (tok.size() < 2 || (tok[0] != 'R' && tok[0] != 'r'))
        fail(lineNo, "expected a register like 'R3', got '" + tok + "'");
    for (size_t i = 1; i < tok.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(tok[i])))
            fail(lineNo, "expected a register like 'R3', got '" + tok + "'");
    int n = std::stoi(tok.substr(1));
    if (n < 0 || n >= NUM_REGS)
        fail(lineNo, "register out of range (0.." + std::to_string(NUM_REGS - 1) + "): '" + tok + "'");
    return n;
}

int32_t parseInt(const std::string& tok, int lineNo) {
    try {
        size_t consumed = 0;
        int value = std::stoi(tok, &consumed);
        if (consumed != tok.size()) throw std::invalid_argument("trailing characters");
        return static_cast<int32_t>(value);
    } catch (const std::exception&) {
        fail(lineNo, "expected an integer, got '" + tok + "'");
    }
}

Instruction parseInstruction(const std::string& text, int lineNo, int pcIndex) {
    std::vector<std::string> tok = tokenize(text);
    if (tok.empty()) fail(lineNo, "empty instruction");

    Instruction ins;
    ins.valid = true;
    ins.pc = pcIndex;
    ins.text = text;

    std::string mnem = toUpper(tok[0]);
    auto expectArgs = [&](size_t n) {
        if (tok.size() != n + 1)
            fail(lineNo, mnem + " expects " + std::to_string(n) + " operand(s)");
    };

    if (mnem == "LOAD") {
        // LOAD Rd, offset(Rs)  ->  tokens: LOAD Rd offset Rs
        expectArgs(3);
        ins.op = Opcode::LOAD;
        ins.rd = parseReg(tok[1], lineNo);
        ins.imm = parseInt(tok[2], lineNo);
        ins.rs1 = parseReg(tok[3], lineNo);
        ins.usesRs1 = true;
        ins.hasDest = true;
    } else if (mnem == "STORE") {
        // STORE Rs, offset(Rd)  ->  tokens: STORE Rs offset Rd
        // Rs (value to store) becomes rs2; Rd (address base) becomes rs1.
        // Neither is a destination -- STORE never writes a register.
        expectArgs(3);
        ins.op = Opcode::STORE;
        ins.rs2 = parseReg(tok[1], lineNo);
        ins.imm = parseInt(tok[2], lineNo);
        ins.rs1 = parseReg(tok[3], lineNo);
        ins.usesRs1 = true;
        ins.usesRs2 = true;
    } else if (mnem == "ADD" || mnem == "SUB" || mnem == "AND" || mnem == "OR") {
        expectArgs(3);
        ins.op = mnem == "ADD" ? Opcode::ADD : mnem == "SUB" ? Opcode::SUB : mnem == "AND" ? Opcode::AND : Opcode::OR;
        ins.rd = parseReg(tok[1], lineNo);
        ins.rs1 = parseReg(tok[2], lineNo);
        ins.rs2 = parseReg(tok[3], lineNo);
        ins.usesRs1 = true;
        ins.usesRs2 = true;
        ins.hasDest = true;
    } else if (mnem == "BEQ") {
        expectArgs(3);
        ins.op = Opcode::BEQ;
        ins.rs1 = parseReg(tok[1], lineNo);
        ins.rs2 = parseReg(tok[2], lineNo);
        ins.imm = parseInt(tok[3], lineNo);
        ins.usesRs1 = true;
        ins.usesRs2 = true;
    } else if (mnem == "NOP") {
        expectArgs(0);
        ins.op = Opcode::NOP;
    } else {
        fail(lineNo, "unknown mnemonic '" + tok[0] + "'");
    }
    return ins;
}

void parseDirective(const std::string& line, int lineNo, ParsedProgram& prog) {
    size_t eq = line.find('=');
    if (eq == std::string::npos)
        fail(lineNo, "directive missing '=': '" + line + "'");
    std::string left = trim(line.substr(0, eq));
    std::string right = trim(line.substr(eq + 1));
    int32_t value = parseInt(right, lineNo);

    std::vector<std::string> ltok = tokenize(left);
    if (ltok.size() != 2)
        fail(lineNo, "malformed directive: '" + line + "'");
    std::string kind = toUpper(ltok[0]);

    if (kind == ".REG") {
        int reg = parseReg(ltok[1], lineNo);
        prog.initRegs[static_cast<size_t>(reg)] = value;
    } else if (kind == ".MEM") {
        int32_t addr = parseInt(ltok[1], lineNo);
        prog.initMem.emplace_back(static_cast<uint32_t>(addr), value);
    } else {
        fail(lineNo, "unknown directive '" + ltok[0] + "'");
    }
}

} // namespace

ParsedProgram parseProgram(const std::string& path) {
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("could not open program file: " + path);

    ParsedProgram prog;
    std::string rawLine;
    int lineNo = 0;
    while (std::getline(file, rawLine)) {
        ++lineNo;
        std::string line = trim(stripComment(rawLine));
        if (line.empty()) continue;

        if (line[0] == '.') {
            parseDirective(line, lineNo, prog);
        } else {
            prog.instrs.push_back(parseInstruction(line, lineNo, static_cast<int>(prog.instrs.size())));
        }
    }
    return prog;
}

} // namespace sim
