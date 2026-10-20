# The oracle

The oracle is how a port is proved. It runs the game's original code and our C++ port on the same
memory, and checks that both leave the same memory behind and return the same value. A port that
does not match is not done, however plausible it looks. It works as in rac1-native-game
([its Oracle page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/oracle.md)); here
it exists before the first port, and every port ships with its batch.

It lives in `tests/oracle/`. It is a developer tool: players never build it, and it needs game data
that is never in this repository.

## What it is

One program, `ovl_oracle`, made of **batches**: `tests/oracle/batch_<N>.cpp`, each checking the
ports of one piece of work. Each check names an original function by its address and the C++
function that ports it, and runs both many times:

1. The EE's memory is set up as the game has it at some moment: the boot ELF as the PS2's kernel
   loads it (`setup_boot`), and later levels laid out from the disc or RAM dumps of the game running.
2. The check varies the state the function reads: every case is different.
3. The original function runs in the R5900 interpreter (`runtime/ee/ee_interpreter.cpp`), from the
   game's own MIPS code. Its memory and its return value are kept.
4. The memory is put back as it was, and the port runs on it.
5. The whole of the EE's 32 MB of RAM and the scratchpad must be identical, word for word, and so
   must the return value. A difference is printed: the address, the original's word, the port's.

The interpreter is not an emulator: no timing, no interrupts, no GS, VIF or IOP; hardware registers
read as 0. The float arithmetic is the EE's on both sides (`runtime/ee/ps2_fpu.h`).

## Building and running

The oracle needs the **NTSC-U disc** (`SCUS-97353`): the batches name the original functions by
their NTSC-U addresses.

```sh
./setup.sh --iso <your SCUS-97353 image>
cmake -B build -DRAC3_ORACLE=ON
cmake --build build --target ovl_oracle -j 4
build/tests/ovl_oracle --batch 1
```

It prints one line per check (`ok (40 cases)`, or the differences), then `PASS` or `FAIL`. The exit
code is 0 for a pass, 1 for a failure, and 77 when the disc's files are missing.

| Variable | What it does |
|---|---|
| `ORACLE_ONLY=<name>` | Runs only the check of that name. |
| `ORACLE_FOCUS=<name>[:<case>]` | Runs only that check (or one of its cases), with the same random cases as a full run. |
| `ORACLE_SEED=n` | Another random sequence: other cases. |
| `ORACLE_BAD_MAX=n`, `ORACLE_DIFFS=n` | How many failing cases are described, and how many differing words each. |
| `ORACLE_STACK=1` | When the original stops in the interpreter, prints where. |
| `RAC3_ORACLE_DUMPS=<dir>` | Where the RAM dumps are (default `assets/dumps/oracle`). |

## Adding a batch

1. Take the next free number and write `tests/oracle/batch_<N>.cpp`. Start it with a header that
   says what it proves (the functions, by address) and, if it reads RAM dumps, exactly how to record
   them.
2. Write `void batch_<N>()` in `namespace rac3::oracle`, starting with
   `if (g_only_batch != 0 && g_only_batch != N) return; g_batch = N;`, and a `check()` per port.
3. Declare it in `ovl_oracle.h` and call it from `main` in `ovl_oracle.cpp`.
4. Run it until it passes.

A batch holds only our own code, addresses and test logic. It never copies bytes, tables or text
from the game: a value a check needs is read from the disc or from a dump when the batch runs.

## The dumps

RAM dumps live in `assets/dumps/oracle/` (or `RAC3_ORACLE_DUMPS`), never in the repository. A dump can
come from the original game in PCSX2: a savestate (`.p2s`) is a zip archive whose `eeMemory.bin` is the
32 MB of EE RAM.
