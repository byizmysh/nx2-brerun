#!/usr/bin/env python3
"""Exercise the production read-only current-application reader with host PM stubs."""

from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src/layered/launch_observation_switch.c"


def extract_reader() -> str:
    source = SOURCE.read_text()
    signature = "uint64_t iz_other_running_program(void)"
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    index = opening + 1
    while depth:
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
        index += 1
    return source[start:index]


PREAMBLE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t u64;
typedef uint32_t Handle;
typedef int Result;
#define CUR_PROCESS_HANDLE ((Handle)0xffff8001u)
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)

enum { FAIL_NONE, FAIL_SELF, FAIL_INIT, FAIL_FIRST_PID, FAIL_PROGRAM, FAIL_SECOND_PID };
static int failure, app_calls, program_calls, starts, closes;
static u64 self_pid, first_pid, second_pid, program_id;

static Result svcGetProcessId(u64 *out, Handle handle) {
    assert(handle == CUR_PROCESS_HANDLE);
    if (failure == FAIL_SELF) return 1;
    *out = self_pid;
    return 0;
}
static Result pmdmntInitialize(void) {
    ++starts;
    return failure == FAIL_INIT ? 1 : 0;
}
static void pmdmntExit(void) { ++closes; }
static Result pmdmntGetApplicationProcessId(u64 *out) {
    ++app_calls;
    if ((app_calls == 1 && failure == FAIL_FIRST_PID) ||
        (app_calls == 2 && failure == FAIL_SECOND_PID)) return 1;
    *out = app_calls == 1 ? first_pid : second_pid;
    return 0;
}
static Result pmdmntGetProgramId(u64 *out, u64 pid) {
    ++program_calls;
    assert(pid == first_pid);
    if (failure == FAIL_PROGRAM) return 1;
    *out = program_id;
    return 0;
}
'''

HARNESS = r'''
static void reset(void) {
    failure = app_calls = program_calls = starts = closes = 0;
    self_pid = 11;
    first_pid = second_pid = 42;
    program_id = UINT64_C(0x0100000000002000);
}

static void check(u64 expected, bool opened) {
    assert(iz_other_running_program() == expected);
    assert(closes == (opened ? 1 : 0));
    assert(starts == (failure == FAIL_SELF ? 0 : 1));
}

int main(void) {
    reset(); check(program_id, true);
    assert(app_calls == 2 && program_calls == 1);

    reset(); failure = FAIL_SELF; check(0, false);
    reset(); self_pid = 0;
    assert(!iz_other_running_program() && !starts && !closes);
    reset(); failure = FAIL_INIT; check(0, false);
    reset(); failure = FAIL_FIRST_PID; check(0, true);
    reset(); first_pid = 0; check(0, true);
    reset(); first_pid = self_pid; check(0, true);
    reset(); failure = FAIL_PROGRAM; check(0, true);
    reset(); program_id = 0; check(0, true);
    reset(); failure = FAIL_SECOND_PID; check(0, true);
    reset(); second_pid = 0; check(0, true);
    reset(); second_pid = 43; check(0, true);
    reset(); second_pid = self_pid; check(0, true);

    puts("Current application reader: stable other PID and Program ID accepted; failures, self, and PID switching rejected.");
    return 0;
}
'''


def main() -> None:
    with tempfile.TemporaryDirectory(prefix="brerun-recovery-process-") as temp:
        root = Path(temp)
        source = root / "reader.c"
        binary = root / "reader"
        source.write_text(PREAMBLE + "\n" + extract_reader() + "\n" + HARNESS)
        subprocess.run(
            ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", str(source), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
