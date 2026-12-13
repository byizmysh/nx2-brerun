# LayeredFS save modules used by BreRun

BreRun embeds the original `standin.nso` from nx2-flow 0.6.4 in the NRO. No separate SD companion is required. Its SHA-256 is `2b3b354016a0ecd265067edc8981f7dff1edcb3147e50c6ce8b2486e52f92b3c`. The build verifies the release file before embedding it. A session copy receives the game's save slot when direct SD saves are active.

**Service stand-in** is enabled by default for supported 64-bit Switch games and native Switch 2 games. The module cannot run in 32-bit games. Direct microSD saving requires a different donor. The original module keeps one directory per profile. Switch 2 Editions retain the existing selection rules.

BreRun also embeds a [separate Switch 2 module](switch2/README.md). Only native Switch 2 games with a different Switch 2 donor and direct microSD saving use it. It keeps shared device data in the selected slot alongside the profile directories. Other save types can still use the system filesystem. The launcher checks the selected module before staging.

The stock module writes no BreRun diagnostics during play. The launcher retains its pre-session slot backup and donor comparison for direct SD sessions. With direct SD saves off or unavailable during preparation, the legacy save and restore route applies. Its journal is recovered when BreRun next opens.

The official release and its source identify the module and its license. Local source references and digests are recorded in `upstream.json`. [nx2-flow v0.6.4](https://github.com/Olmectron/nx2-flow/releases/tag/v0.6.4)
