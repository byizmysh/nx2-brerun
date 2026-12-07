# nx2-flow save module used by BreRun

BreRun embeds the original `standin.nso` from nx2-flow 0.6.4 in the NRO. No separate SD companion is required. Its SHA-256 is `2b3b354016a0ecd265067edc8981f7dff1edcb3147e50c6ce8b2486e52f92b3c`. The build verifies the release file before embedding it. A session copy receives the game's save slot when direct SD saves are active.

**Service stand-in** defaults to On for 64-bit Switch games and Off for Switch 2 games and Switch 2 Editions. Native Switch 2 games and Editions can opt in per game to verify the updated module on the console. The module cannot run in 32-bit games. **Saves on the card** requires the module and a different donor. Each profile gets a separate folder inside the selected slot. Only supported account saves use this route. Other requests may reach the console's filesystem.

The stock module writes no BreRun diagnostics during play. The launcher retains its pre-session slot backup and donor comparison for direct SD sessions. With direct SD saves off or unavailable during preparation, the legacy save and restore route applies. Its journal is recovered when BreRun next opens.

The official release and its source identify the module and its license. Local source references and digests are recorded in `upstream.json`. [nx2-flow v0.6.4](https://github.com/Olmectron/nx2-flow/releases/tag/v0.6.4)
