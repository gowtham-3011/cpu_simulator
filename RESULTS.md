# Results

Full captured output from all four sample programs, run with the binary
built as described in [README.md](README.md). Every run below reports
`PASS` against the single-cycle reference model. The commands are exactly
what you'd run yourself: `./sim programs/<file>.txt [options]`.

## 1. Forwarding vs. stall-only vs. naive (`forwarding_demo.txt`)

Five back-to-back `ADD`/`SUB` instructions, each depending on the result of
the one directly before it -- the textbook case for EX/MEM and MEM/WB
forwarding, with no loads or branches to complicate the picture.

### Default (forwarding enabled)

```
$ ./sim programs/forwarding_demo.txt
Program: programs/forwarding_demo.txt (5 static instructions)
Cache:   256B, 2-way set-associative, 16B blocks, LRU, hit=1 cyc / miss=20 cyc
Hazards: forwarding enabled (load-use hazard still stalls 1 cycle)

--- Cycle-by-Cycle Pipeline Diagram ---
Instr              |    1   2   3   4   5   6   7   8   9
-------------------+-------------------------------------
I1: ADD R3, R1, R2 |   IF  ID  EX  ME  WB
I2: ADD R4, R3, R2 |       IF  ID  EX  ME  WB
I3: ADD R5, R4, R2 |           IF  ID  EX  ME  WB
I4: ADD R6, R5, R2 |               IF  ID  EX  ME  WB
I5: SUB R7, R6, R1 |                   IF  ID  EX  ME  WB

--- Pipeline Events (stalls, flushes, cache misses) ---
(none)

--- Summary ---
Total cycles:              9
Instructions completed:    5
IPC:                       0.556
Stall cycles by cause:
  load-use hazard:         0
  RAW hazard (no-forward): 0
  control hazard (branch): 0  (0 mispredicted)
  cache miss:              0
  total:                   0

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

Every instruction overlaps perfectly with the one before it -- zero stalls,
because `EX/MEM -> EX` forwarding supplies each `ADD`'s operand the cycle
its predecessor's result is ready. 9 cycles is exactly `n + 4` (5
instructions + 4 cycles to fill/drain a 5-stage pipeline), the theoretical
minimum for this program.

### `--no-forward` (stall-only)

```
$ ./sim programs/forwarding_demo.txt --no-forward
Hazards: stall-only (forwarding disabled)

--- Cycle-by-Cycle Pipeline Diagram ---
Instr              |    1   2   3   4   5   6   7   8   9  10  11  12  13  14  15  16  17
-------------------+---------------------------------------------------------------------
I1: ADD R3, R1, R2 |   IF  ID  EX  ME  WB
I2: ADD R4, R3, R2 |       IF  ID  ID  ID  EX  ME  WB
I3: ADD R5, R4, R2 |                   IF  ID  ID  ID  EX  ME  WB
I4: ADD R6, R5, R2 |                               IF  ID  ID  ID  EX  ME  WB
I5: SUB R7, R6, R1 |                                           IF  ID  ID  ID  EX  ME  WB

--- Pipeline Events (stalls, flushes, cache misses) ---
Cycle    3: stall (forwarding disabled): ADD R4, R3, R2 waits on ADD R3, R1, R2
Cycle    4: stall (forwarding disabled): ADD R4, R3, R2 waits on ADD R3, R1, R2
Cycle    6: stall (forwarding disabled): ADD R5, R4, R2 waits on ADD R4, R3, R2
Cycle    7: stall (forwarding disabled): ADD R5, R4, R2 waits on ADD R4, R3, R2
Cycle    9: stall (forwarding disabled): ADD R6, R5, R2 waits on ADD R5, R4, R2
Cycle   10: stall (forwarding disabled): ADD R6, R5, R2 waits on ADD R5, R4, R2
Cycle   12: stall (forwarding disabled): SUB R7, R6, R1 waits on ADD R6, R5, R2
Cycle   13: stall (forwarding disabled): SUB R7, R6, R1 waits on ADD R6, R5, R2

--- Summary ---
Total cycles:              17
Instructions completed:    5
IPC:                       0.294
Stall cycles by cause:
  load-use hazard:         0
  RAW hazard (no-forward): 8
  total:                   8

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

Every dependent pair now costs exactly 2 stall cycles (the producer has to
reach `MEM/WB` before the same-cycle register-file bypass makes its value
visible) -- 4 dependent pairs x 2 cycles = 8 stall cycles, taking the
program from 9 to 17 cycles. Still fully correct, just slower.

### `--no-hazard-detection` (naive baseline)

```
$ ./sim programs/forwarding_demo.txt --no-hazard-detection
Hazards: NONE (naive baseline -- wrong results are expected)

[same 9-cycle diagram as the forwarding case, no stalls]

--- Correctness Check (vs. single-cycle reference model) ---
FAIL -- pipelined final state diverges from the reference model.
(expected: --no-hazard-detection is the naive baseline that
 demonstrates why hazard handling is necessary in the first place.)
  Register    pipelined    reference
  R0                   0            0
  R1                   1            1
  R2                   2            2
  R3                   3            3
  R4                   2            5  <-- MISMATCH
  R5                   2            7  <-- MISMATCH
  R6                   2            9  <-- MISMATCH
  R7                  -1            8  <-- MISMATCH
```

Same 9 cycles as the forwarding case (nothing stalls), but every
instruction after the first reads a stale register-file value instead of
the in-flight result -- exactly the bug hazard detection and forwarding
exist to fix. `R3` is correct (nothing depends on it before it retires);
everything downstream of it is wrong.

**Headline number:** forwarding takes this program from **17 cycles / 0.294
IPC to 9 cycles / 0.556 IPC -- a 1.9x IPC improvement (47% fewer cycles)**
versus a stall-only pipeline, with the naive (no hazard handling at all)
version being just as fast as forwarding but silently wrong.

## 2. Load-use hazard (`load_use_hazard.txt`)

A `LOAD` immediately followed by an instruction that needs the loaded
value -- run with `--no-cache` so the trace isolates the load-use stall
from cache-miss latency (the program still passes correctness with the
cache enabled; the miss just costs 19 extra cycles for the program's only
memory access, since it's the first touch of that address).

```
$ ./sim programs/load_use_hazard.txt --no-cache
Cache:   disabled (perfect 1-cycle memory)
Hazards: forwarding enabled (load-use hazard still stalls 1 cycle)

--- Cycle-by-Cycle Pipeline Diagram ---
Instr               |    1   2   3   4   5   6   7   8
--------------------+---------------------------------
I1: LOAD R2, 0(R1)  |   IF  ID  EX  ME  WB
I2: ADD  R3, R2, R2 |       IF  ID  ID  EX  ME  WB
I3: SUB  R4, R3, R1 |               IF  ID  EX  ME  WB

--- Pipeline Events (stalls, flushes, cache misses) ---
Cycle    3: load-use stall: ADD  R3, R2, R2 depends on LOAD R2, 0(R1)

--- Summary ---
Total cycles:              8
Instructions completed:    3
IPC:                       0.375
Stall cycles by cause:
  load-use hazard:         1

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

`I2` sits in `ID` for two cycles (3 and 4) instead of one -- the one bubble
forwarding cannot avoid, because `I1`'s loaded value doesn't exist until
`MEM` finishes. `I3`, which depends on `I2` instead, needs zero extra
cycles: ordinary `EX/MEM -> EX` forwarding handles it.

## 3. Branch misprediction (`branch_demo.txt`)

`R1 == R2`, so the `BEQ` (predicted not-taken) is actually taken --
a misprediction that must flush the two instructions fetched right behind
it.

```
$ ./sim programs/branch_demo.txt --no-cache
--- Cycle-by-Cycle Pipeline Diagram ---
Instr              |    1   2   3   4   5   6   7   8   9  10
-------------------+-----------------------------------------
I1: ADD R4, R1, R2 |   IF  ID  EX  ME  WB
I2: BEQ R1, R2, 2  |       IF  ID  EX  ME  WB
I3: ADD R5, R1, R2 |           IF  ID
I4: SUB R6, R1, R2 |               IF
I5: AND R7, R3, R3 |                   IF  ID  EX  ME  WB
I6: OR  R0, R3, R3 |                       IF  ID  EX  ME  WB

--- Pipeline Events (stalls, flushes, cache misses) ---
Cycle    4: branch TAKEN (mispredicted, assumed not-taken): BEQ R1, R2, 2 -> redirecting fetch to instruction index 4

--- Summary ---
Total cycles:              10
Instructions completed:    4
IPC:                       0.400
Stall cycles by cause:
  control hazard (branch): 2  (1 mispredicted)

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

`I3` and `I4` are visibly fetched (and `I3` partially decoded) before being
squashed at cycle 4 -- they never reach `EX`/`MEM`/`WB`, so `R5` and `R6`
are never written. Only 4 of the 6 fetched instructions actually retire;
IPC (0.400) reflects that directly. The reference-model PASS confirms the
squashed instructions truly had zero effect on architectural state.

## 4. Cache configuration comparison (`cache_loop.txt`)

Loops 8 times over the same 4 words (addresses 0, 4, 8, 12 -- 16 contiguous
bytes), reloading all four every iteration: 32 total `LOAD`s touching only
4 distinct memory locations. First loop iteration (cache config: 256B,
2-way, 16B blocks) -- the diagram repeats this shape for all 8 iterations:

```
$ ./sim programs/cache_loop.txt --cache-size 256 --assoc 2 --block-size 16
Instr                |    1   2   3   4   5   6   7   8   9  10  11  12  13  14  15  16  17  18  19  20
---------------------+---------------------------------------------------------------------------------
I1: LOAD R4, 0(R0)   |   IF  ID  EX  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME  ME
I2: LOAD R5, 4(R0)   |       IF  ID
I3: LOAD R6, 8(R0)   |           IF
...
Cycle    4: cache MISS on LOAD R4, 0(R0) (addr=0) -- stalling 19 more cycle(s)
...
--- Summary ---
Total cycles:              95
Instructions completed:    56
IPC:                       0.589
Cache:                     32 accesses, 31 hits, 1 misses, hit rate = 96.9%

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

With 16-byte blocks, all four addresses (0, 4, 8, 12) fall in the *same*
cache block. Only the very first access ever misses; every one of the
other 31 accesses -- including all three remaining loads of the first
iteration and all four loads of the next seven iterations -- hits. The
whole 20-cycle miss penalty (`ME` repeated) is visibly paid exactly once
in the trace.

### Same program, 4-byte blocks

```
$ ./sim programs/cache_loop.txt --cache-size 256 --assoc 2 --block-size 4
Cycle    4:  cache MISS on LOAD R4,  0(R0) -- stalling 19 more cycle(s)
Cycle   24:  cache MISS on LOAD R5,  4(R0) -- stalling 19 more cycle(s)
Cycle   44:  cache MISS on LOAD R6,  8(R0) -- stalling 19 more cycle(s)
Cycle   64:  cache MISS on LOAD R7, 12(R0) -- stalling 19 more cycle(s)
...
--- Summary ---
Total cycles:              152
Instructions completed:    56
IPC:                       0.368
Cache:                     32 accesses, 28 hits, 4 misses, hit rate = 87.5%

--- Correctness Check (vs. single-cycle reference model) ---
PASS -- final register file and memory match the reference model.
```

Each of the 4 addresses is now its own block, so each is a compulsory
miss on its first touch (4 misses total) but still stays resident for
every later iteration (no eviction -- the working set fits easily in a
256B, 2-way cache regardless of block size here). More, smaller misses
paid up front instead of one larger one: same correctness, worse
performance.

### Same program, cache disabled (perfect-memory baseline)

```
$ ./sim programs/cache_loop.txt --no-cache
--- Summary ---
Total cycles:              76
Instructions completed:    56
IPC:                       0.737
```

## Headline comparison numbers

| Configuration | Cycles | IPC | Stall cycles | Cache hit rate |
|---|---|---|---|---|
| `forwarding_demo.txt`, forwarding (default) | 9 | 0.556 | 0 | n/a |
| `forwarding_demo.txt`, `--no-forward` | 17 | 0.294 | 8 | n/a |
| `forwarding_demo.txt`, `--no-hazard-detection` | 9 | 0.556 | 0 | **FAILS correctness** |
| `load_use_hazard.txt`, forwarding + `--no-cache` | 8 | 0.375 | 1 | n/a |
| `branch_demo.txt`, `--no-cache` | 10 | 0.400 | 2 | n/a |
| `cache_loop.txt`, `--no-cache` (perfect memory) | 76 | 0.737 | 16 (branch only) | n/a |
| `cache_loop.txt`, 16B blocks | 95 | 0.589 | 35 | **96.9%** |
| `cache_loop.txt`, 4B blocks | 152 | 0.368 | 92 | **87.5%** |

Two numbers worth quoting directly:

- **Forwarding vs. stall-only: 1.9x higher IPC (0.294 -> 0.556), 47% fewer
  cycles (17 -> 9)** on a chain of dependent arithmetic instructions,
  with the load-use hazard still correctly costing exactly one stall cycle
  even with forwarding enabled.
- **Cache block size: 96.9% vs. 87.5% hit rate** on the same repeated-access
  loop (256B, 2-way associative, comparing 16-byte vs. 4-byte blocks),
  a 60% reduction in cache-miss stall cycles (76 -> 19) purely from letting
  spatially-adjacent words share a block.
