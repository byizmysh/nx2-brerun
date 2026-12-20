# Managed return experiment

The experiment has a foreground loop and one CPU worker that it owns. The
sidebar posts a request to that loop. The running Direct engines do not
provide this ownership model. This NRO is a separate test, with no game
payload, game saves, hardware decoding, or guest GPU submissions.

## Build and verification

Run `bash check.sh` for the host test. The tests use ASan and UBSan, real
POSIX threads, temporary files, and simulated device completion and NRO
scheduling. They exercise concurrent requests, cancellation, delayed writes,
an outstanding device fence and retry at each shutdown phase.

With BreRun's libounce toolchain and font dependencies installed, run
`bash build.sh OUT`. An optional second argument is a directory containing
BreRun's generated `font.h` and `nx2-brerun-atlas.bin`. The output is
`brerun-return-test.nro`. Keep it separate from the installed BreRun NRO.

The test requires a loader with next-load support and a readable BreRun NRO
at `sdmc:/switch/nx2-brerun/nx2-brerun.nro`. The moving bar shows the worker
is alive. Hold **+ and −** together, select **Return to BreRun**, then press
**A** again. **B** cancels the confirmation. A successful hardware check
requires the library to open without relaunching the host and a clean
loader report for the test NRO. This would establish a managed NRO handoff
only. Selecting **Resume** must leave the worker running.

## Ownership and limits

Keep one BrOwner alive from startup through the last input callback. Only
the original owner advances the stop sequence, outside presentation and
input locks. No callback may return BR_DONE just because it requested an
operation or a timer expired. A pending stage retains its resources.
A failed stage can be retried without replaying completed stages.

The owner must close admission to new work, finish writes, stop and join
every worker, drain pending device work, release session storage and schedule
the next NRO. The owner itself must still be able to return normally. In the
test all rendering is done on the foreground thread, and the owner closes
its own framebuffer before returning from main. The test reads the
BreRun file header and appends brief stage records to
`sdmc:/switch/brerun-return-test/return-test.log`. It writes at most 48
records per run and stops logging at 64 KiB. No game files are modified.
The stage numbers are hexadecimal. Completion of 2 accepts the request,
3 finishes writes, 4 joins the worker, 5 drains rendering, 6 releases the
allocation and 7 completes the handoff step. Check for an explicit
`envSetNextLoad 00000000` and the absence of a system exit. A scheduled
handoff alone cannot confirm library startup.

Direct hands its original thread to the game's SDK. The overlay has no
completion signal for the game's own threads, outstanding writes and
graphics or audio work. Neither a menu pause nor a successful request to
[set the next NRO](https://switchbrew.github.io/libnx/env_8h.html) establishes
that these resources are free. Do not register this test's callbacks for a
Direct title or treat an application exit as a session exit.
