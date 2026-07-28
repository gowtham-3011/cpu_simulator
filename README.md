# Pipelined CPU & Cache Simulator

A cycle-accurate simulator for a 5-stage in-order pipeline (Fetch, Decode,
Execute, Memory, Writeback) with data/control hazard handling, EX-stage
forwarding, and a configurable set-associative cache sitting in the Memory
stage. Written in C++17 with no external dependencies.

Every run is checked for correctness against a separate single-cycle
(non-pipelined) interpreter of the same program: if the pipelined final
register file and memory don't match that reference, the tool says so
explicitly. See [RESULTS.md](RESULTS.md) for full captured output from all
four sample programs and the cycle-count/hit-rate comparisons.

## Contents

```
src/
  state.h          RegisterFile + Memory (shared by the pipeline and the reference model)
  instruction.h/.cpp   ISA definition, program-text parser, initial-state directives
  cache.h/.cpp     set-associative LRU cache
  reference.h/.cpp single-cycle golden model, used only for the correctness check
  pipeline.h/.cpp  the 5-stage pipeline: hazard detection, forwarding, cache integration
  simulator.h/.cpp CLI-facing driver: runs the pipeline + reference model, prints reports
  main.cpp         argv parsing
programs/          four sample programs, one per hazard type
CMakeLists.txt
RESULTS.md         captured trace/summary output + the forwarding vs. stall-only
                   and cache-config comparisons
```

## Building

```
cmake -S . -B build
cmake --build build --config Release
./build/sim programs/forwarding_demo.txt
```

Or compile directly, no build system required:

```
g++ -std=c++17 -O2 -o sim src/main.cpp src/instruction.cpp src/cache.cpp src/reference.cpp src/pipeline.cpp src/simulator.cpp
```

**If you're on Windows with a MinGW/MSYS2 toolchain that isn't on `PATH`**,
invoke `g++` via its full path with the toolchain's own `bin/` directory
*also* added to `PATH` for that command (e.g.
`C:\msys64\ucrt64\bin\g++.exe` needs `C:\msys64\ucrt64\bin` in `PATH`) --
`cc1plus.exe` depends on DLLs there and otherwise fails silently, and
running the resulting binary without those DLLs resolvable produces
intermittent crashes rather than a clean error. The CMake build links
`-static` on MinGW for exactly this reason: the shipped `sim.exe` has no
runtime DLL dependency at all.

## Usage

```
./sim <program_file> [options]

Cache options:
  --cache-size <bytes>     total cache size in bytes (default 256)
  --assoc <n>              set associativity (default 2)
  --block-size <bytes>     cache block size in bytes (default 16)
  --hit-latency <cycles>   cycles for a cache hit (default 1)
  --miss-penalty <cycles>  cycles for a cache miss (default 20)
  --no-cache               disable the cache (perfect 1-cycle memory)

Hazard-handling options:
  --no-forward             disable EX-stage forwarding (stall-only pipeline)
  --no-hazard-detection    disable all data-hazard handling (naive baseline --
                           produces WRONG results on purpose, for comparison)

Output options:
  --quiet                  suppress the cycle-by-cycle diagram
  --no-verify              skip the single-cycle reference correctness check
  --max-cycles <n>         safety cutoff on simulated cycles (default 200000)
```

Example:

```
./sim programs/cache_loop.txt --cache-size 256 --assoc 2 --block-size 16
```

## The ISA

A deliberately small toy instruction set:

| Instruction | Semantics |
|---|---|
| `LOAD Rd, offset(Rs)` | `Rd <- MEM[Rs + offset]` |
| `STORE Rs, offset(Rd)` | `MEM[Rd + offset] <- Rs` |
| `ADD/SUB/AND/OR Rd, Rs1, Rs2` | `Rd <- Rs1 op Rs2` |
| `BEQ Rs1, Rs2, offset` | `if (Rs1 == Rs2) PC <- PC + 1 + offset` |
| `NOP` | no-op |

8 registers, `R0`–`R7`; `R0` is hardwired to zero (MIPS/RISC-V convention).
Memory is a flat 4096-byte, word-addressed space. Branch offsets are
relative to the instruction *after* the branch, matching how real PC-relative
branches are usually encoded.

The ISA has no way to load an immediate constant into a register (no
`ADDI`/`LI`), so program files support two directives that establish
*initial* architectural state before execution begins -- they are not
instructions and don't consume a program-counter slot:

```
.reg R1 = 5      # R1 = 5 before cycle 1
.mem 0 = 111     # MEM[0] = 111 before cycle 1
```

One consequence worth knowing if you write your own programs: with no
dedicated jump instruction, `BEQ R0, R0, offset` (comparing a register
against itself, always true) is the idiom used for an unconditional jump --
see `programs/cache_loop.txt` for a loop built entirely out of this and
`BEQ`. Branch offsets are plain numbers, not labels -- there's no assembler
here doing symbol resolution, so sample programs include the arithmetic as
comments.

## Pipeline design

Five stages, four pipeline registers (`IF/ID`, `ID/EX`, `EX/MEM`,
`MEM/WB`), one instruction advancing through all of them per cycle absent a
stall. `Pipeline::tick()` in `src/pipeline.cpp` processes stages in
**WB -> MEM -> EX -> ID -> IF** order every cycle -- reverse pipeline
order -- so that each stage reads pipeline-register state left over from
*last* cycle before anything this cycle overwrites it, then commits all
four registers at once at the end of the function. This mirrors how the
actual hardware registers latch on a single clock edge, without needing a
separate "shadow copy" of the whole pipeline.

### Data hazards: forwarding + the load-use stall

Register writes happen in the "first half" of WB, so a same-cycle read in
ID already observes them -- the standard write-first-half/read-second-half
convention. That alone resolves any hazard where the producer has already
reached WB. What's left is a value still sitting in `ID/EX` or `EX/MEM`
that the register file doesn't know about yet:

- **EX/MEM -> EX** and **MEM/WB -> EX** forwarding (`Pipeline::forwardValue`)
  cover both of those cases by feeding the ALU a value straight from the
  pipeline register that holds it, instead of the stale register-file read.
  EX/MEM (the instruction directly ahead) takes priority over MEM/WB (two
  instructions ahead) since it's fresher.
- **Load-use is the one case forwarding can't fix.** A `LOAD` doesn't have
  its data until MEM finishes -- one stage later than an ALU instruction's
  EX result -- so if the very next instruction needs that value, there is
  nothing yet to forward. `Pipeline::runID` detects exactly this pattern
  (`ID/EX` holds a load whose destination register the instruction in `ID`
  needs) and inserts one bubble: freeze `IF/ID` and `PC`, feed EX a bubble
  for one cycle. On the next cycle the load has reached `MEM/WB`, and the
  ordinary `MEM/WB -> EX` forward supplies the value.

`--no-forward` disables the EX-stage bypass entirely, turning every RAW
hazard -- not just load-use -- into a stall: `runID` then blocks in ID
whenever *either* `ID/EX` or `EX/MEM` still holds the producer, and waits
until it reaches `WB` (where the same-cycle register-file bypass makes it
visible). This is what the "stall-only" pipeline in the build plan means,
and it's a real, correct, just-slower pipeline -- see `RESULTS.md` for the
cycle-count difference on the same program.

`--no-hazard-detection` goes further and disables forwarding *and*
stalling both, so stale register-file reads flow straight into EX. Nothing
in the pipeline structure prevents this -- it exists purely to reproduce
the "naive pipeline gives wrong answers" step from the build plan, and the
correctness check will report FAIL for any program with a genuine hazard
run this way.

### Control hazards: predict-not-taken, resolve in EX, flush on misprediction

`BEQ` is resolved in EX (after forwarding is applied to its two compare
operands), using static not-taken prediction: fetch just keeps advancing
sequentially. If the branch turns out taken, that guess was wrong, and by
the time EX finds out, two more instructions have already been fetched
under the bad assumption -- one now sitting in `ID`, one in `IF` this same
cycle. Both are squashed (`runID`/`runIF` turn them into bubbles) and the
PC is redirected to the branch target, a fixed 2-cycle misprediction
penalty. This branch handling is unconditional -- it isn't affected by
`--no-forward` or `--no-hazard-detection`, since it's a structural
correctness requirement rather than a hazard-avoidance optimization.

### Cache: blocking, set-associative, LRU

The cache (`src/cache.cpp`) sits in the MEM stage in front of a flat data
memory. It's a **blocking** cache: there's no support for multiple
outstanding misses, so a miss stalls the *entire* pipeline (`PC`, `IF/ID`,
`ID/EX`, `EX/MEM` all freeze) until the access completes --
`Pipeline::tick()`'s `memStallCyclesLeft_` counter implements this, and it's
a distinct mechanism from the data/control hazard logic above (a
structural hazard: the memory system can only service one request at a
time). Replacement is LRU, tracked with a logical clock per access rather
than a real timestamp.

## Correctness verification

`src/reference.cpp` is a plain fetch-execute-repeat interpreter with no
pipelining, forwarding, or cache timing at all -- it exists purely as a
golden model. `runSimulator` always runs it (unless `--no-verify`) on the
same parsed program and initial state, then compares the pipelined
simulator's final register file and memory against it byte-for-byte. This
is what let the hazard-handling logic above be developed with confidence:
build the naive pipeline, watch it FAIL against the reference on a program
with a real hazard, add stalling, watch it PASS (slowly), add forwarding,
watch it still PASS (quickly).

## Design decisions and scope

- **8 registers, 4096 bytes of memory, no labels in branches** -- kept
  deliberately small; see the ISA section above.
- **Blocking cache, no MSHRs** -- matches a simple in-order pipeline; a
  non-blocking cache would need to let independent instructions continue
  past an outstanding miss, which this design doesn't attempt.
- **Branch penalty is always exactly 2 cycles on a misprediction** --
  because resolution happens in EX, two stages after fetch.
- **`.reg`/`.mem` directives are not instructions** -- they establish
  initial state only; see "The ISA" above for why they exist.
