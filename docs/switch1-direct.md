# Switch 1 Direct (experimental)

Press **A** to start a supported 64-bit Switch 1 game with Direct.
This also applies to IZ2S shortcuts. In the library, **ZL** starts
LayeredFS once. Select the title to play on a multi-game card.
In **Saved data**, **A** opens Direct slots and **R** opens LayeredFS
saves. The two modes keep separate saves.

- **NSP / XCI** can be read in place. A prepared folder needs `exefs/` and
  either a single `romfs.bin`, a `romfs.bin/` folder with numbered parts,
  or adjacent files named `romfs.bin.00`, `romfs.bin.01` and so on.
- **NSZ or an NSZ update on microSD**. Direct checks for a prepared copy of
  the game with the update selected in **Updates & DLC**. If it is missing,
  BreRun shows the game and update sizes, extra space needed and estimated
  free space after conversion. Press **A** to write a standalone NSP beside
  the original. Large files use a folder with numbered parts starting at
  **.001**. The update stays separate. Press **B** to cancel.
  BreRun checks the expanded content and reads the new files back before
  offering to remove the original NSZ files. The prompt lists what was
  converted this time — the game, its selected update or both. Press **X**
  to delete the listed originals and play. Press **A** to keep them and
  play, or **B** to keep them and go back. All numbered parts of each
  listed NSZ are included. Other updates, DLC, saves and prepared copies
  stay on the card. Reusing an existing NSP never deletes its source.
- **32-bit games** require LayeredFS.

## First use

1. Close any running game. Hold **R** while starting an installed original
   Switch 1 game to open the launcher. Switch 2 games and Switch 2 Editions
   do not provide the required modules for this step.
2. Open **NX2 BreRun** and press **A** on the library card. The first launch
   prepares the console's own libraries on microSD, verifies the files and
   continues to the game. Later launches reuse the set.
3. If setup asks for a Switch 1 game, close the current host completely and
   repeat step 1. Check free space if writing fails.

For Direct, start BreRun from a Switch 1 game when possible. Some opening
movies play on a Switch 1 host but show a black screen on a Switch 2 host.
You can still use a Switch 2 host after setup. To compare results, keep
the same update, language and Direct slot when you change hosts.

BreRun keeps `compat0.nso.zst`, `compat1.nso.zst` and `compat2.nso.zst`
under `compat/` in its data directory, normally `SD:/switch/nx2-brerun/`
or `SD:/iz2s/modules/nx2-brerun/`. It can reuse a complete set in
`SD:/nx2-brerun/compat/`. Incomplete sets are left in place. Setup uses
`.runtime/compat/` if the primary folder is occupied. These files belong
to your console. Keep them private.

The first use also writes the verified Direct runtime to `.runtime/`.
An incomplete or altered runtime will never be scheduled. The menu and
runtime are distributed as one BreRun NRO.

## User selection

For a game that needs a startup account, choose the player in **Select a user**
just before launch. Cancel to leave the game closed. BreRun checks that the
selected account is still available and never picks the first account in the
list. Games that handle their own player selection keep that flow. Changing
the player does not change the numbered Direct slot.

## Game language

Select **Game language** in the game's options.
**Global default** uses BreRun's **Default game language**. **System** keeps
the console's language, even if the library default is different. Choose a
specific language to override the library setting for this game.

Direct checks the game's declared languages before launch. If the chosen
language is unavailable, it tries English (US), English (UK), then the first
supported language in Nintendo's list. The choice lasts for one run. It never
changes your preferences or save slot. Missing or inconclusive metadata leaves
the original choice intact. This also applies to Switch 2 Direct. LayeredFS
checks explicit language overrides and leaves **System** alone.

## Saved data

BreRun checks the game's actual application ID before creating a save. Direct
uses `contents/<TitleID>/saves/direct/slot-N/`. LayeredFS uses
`contents/<TitleID>/saves/slot-N/`. Existing Direct data takes priority.
A first launch chooses an unused number from 1 to 9, skipping other saves
and backups across both installations. With no available slot the launch stops.
To change Direct slots, open **Y → Saved data** in Direct mode and
press **Y**. Use **R** to switch modes if necessary. **Advanced → Direct save backups** can create
a copy or restore into an unused slot. Check the slot before resuming play.
The active BreRun mod selection is applied in order. Only content files are
supported by this adapter.

## Display and performance

**Direct performance** stores separate frame and display limits per game.
Auto requests 120 Hz for 40 or 120 FPS. The display can decline. A cap cannot
make a game run faster than it can render. Keep the game defaults to start.
The experimental **3D resolution** control sets an internal render height.
Choices are **Game default**, 360p, 480p, 540p, 720p, 900p, 1080p, 1440p and
2160p. The display output keeps its existing size. Some scenes and effects
always use their original size. Higher settings can slow the game or cause
graphical errors. Start with **Game default** and try one step at a time.

The render pool stays capped at 256 MiB. If an increased height above 720p
exhausts that pool, BreRun returns to the game's resolution at the next
frame boundary. The menu shows **Unavailable** and keeps your saved choice.
Choose a lower size or **Game default** to change it. When no pool was
requested at launch, enabling this feature requires restarting the game.
In the in-game menu, press **A** twice to select a new value above 720p.

With **In-game menu** enabled, press **+** and **−** together during play
to open the sidebar or full-screen menu. **Performance HUD** controls whether metrics appear at launch. Press **B** to go back. Changes settle for about a second before saving. The **Experimental
(unstable)** submenu has **Force frame rate** at 60, 90 or 120 FPS. It can
speed up gameplay or desynchronize audio. To disable it outside the game,
select **Frame rate limit** and press **A**. **Reset performance** also
clears forced FPS and render height without changing slots, language or DLC.
The Switch 2 Direct HUD is separate. LayeredFS does not use these controls.

## Building

Use the [v0.8.0 source archive](https://codeload.github.com/Olmectron/nx2-flow/tar.gz/refs/tags/v0.8.0)
as `NXBR_GAME_SOURCE` or cache it at
`~/.cache/nx2-brerun/nx2-flow-0.8.0.tar.gz`.
SHA-256 must equal
`d3ff9936b99f0f2dbffe307c4a5d38e4ba83ebd54589159228b5fd149bdab0da`.
For Direct graphics and frame pacing, use the
[v0.8.2 source archive](https://codeload.github.com/Olmectron/nx2-flow/tar.gz/refs/tags/v0.8.2)
as `NXBR_GRAPHICS_SOURCE` or cache it at
`~/.cache/nx2-brerun/nx2-flow-0.8.2.tar.gz`. Its SHA-256 must equal
`7bf0ad000f72e3c77b017116b727783de8a066ffa9a9bb0d0a62b76d8871fd98`.
The build is offline. The adapter in `tools/build_game_engine.py` extracts
the game loader, USB reader and menu compatibility helper into the temporary build tree.
It links BreRun settings and storage and disables cross-title save lookup.
The runtime ships inside the BreRun NRO.

## Graphics startup failures

If the log reaches `nvnMemoryPoolInitialize`, the compatibility modules have
already been loaded. A failed pool does not by itself prove that the process
has run out of memory or that another library must be installed. Keep the
failed launch log before changing performance settings.

BreRun records the process and graphics budgets at a pool failure. When the
driver exposes its builder getters, it also records the actual requested
size, flags and storage alignment. Failed GPU memory requests include both
attempts' kernel result, service result and reply type, even after the initial
successful-request trace has stopped. These reports have independent limits.
An initial GPU error may be followed by a successful recovery.

For any supported 64-bit Switch 1 game, Direct can use up to 320 MiB of the loader's
existing 512 MiB allowance for render storage. The amount depends on memory
left after accounting for modules, the main stack and the file cache.
BreRun retries a GPU-only, compressible render pool once with separate
pages if both graphics requests returned `0x200F3` for the same range during
initialization and it lies entirely in another live pool on the same device.
This happens automatically. Several pools
can stay active together. Each keeps its own pages until finalization
returns. A failed retry releases only the pages it claimed. If no contiguous
range fits, the original error is returned.

The log records the size of the reserve, early successful retries and
whether the first frame submission returned. Gameplay still needs to be
confirmed on the console. Switch 2 Direct and LayeredFS do not use this reserve.

Successful loading of the modules and a confirmed user selection are not a
compatibility guarantee for a particular game. Startup still requires a
console test; local fault-injection tests only check error handling and logging.

## External games

For a whole Switch 1 NSP or XCI on a USB drive, **A** starts Direct in
either USB list. **ZL** prepares it on microSD. On **PC Link** press
**A** for Direct or **Y** to copy a whole archive. For a prepared Switch 1
folder on either source, use **A** for Direct. **ZL** installs a USB folder
on microSD or starts a PC folder through LayeredFS. Only external LayeredFS needs protocol 14.
PC Link can also join consecutive numbered NSP/XCI files during reads. Each complete set appears as one entry with its combined size.
For numbered parts on a USB drive, use the microSD import path. A missing drive,
a read error or a change in size stops inspection. A stalled read during play
ends the Direct session after 45 seconds. Save before unplugging a drive.

For local NSP and XCI archives, **Updates & DLC** passes the selected NSP
update to Direct. BreRun prepares NSZ updates automatically. Direct reads matching
NSP add-ons beside the game when an update is active. The Direct DLC preference
and individual add-on switches both apply. A prepared folder already contains
the chosen game version.

Highlight an add-on in **Updates & DLC** to see **Last Direct** below its file
name. For example, `aoc/0007` refers to DLC number 7. The counts show file
replacements and additions made by enabled mods while Direct built that DLC
image. Two packs writing the same file can count as two operations. The
switches show your current choices for the next launch. Changing a switch
leaves the previous result intact. The report cannot tell which files the game
subsequently read. A missing or damaged `direct-addons.bin` in the game's
data directory leaves the result unavailable.

## Diagnosing a black screen in Direct

Open the game's **Advanced → Diagnostics → Game log** after closing the game.
The previous run is available under **Previous game log**. Export both with
**X** if you compared the archive with an existing prepared folder. Keep the
same game version, player, Direct slot and display settings for both runs.

The existing writer adds bounded `[media]` samples roughly every two seconds
at startup and on later state changes. A sample can still be written if an
audio call has not returned. No screenshots, audio samples or buffer contents
are collected.

- `source`, `parts` and `packages` identify the input. `parts` counts local
  parts of the base image. A remote source may have zero local parts.
- `rom` counts RomFS requests, completions, transferred bytes, errors or
  short reads, and reads taking at least 250 ms. A gap between requests and
  completions can be normal while a read is in progress.
- `presents` counts presentation requests. `video_events` and `audio_events`
  count observed first requests for decoder events. `copies` counts actual
  placeholder frame copies made by the fallback. Native video operations
  inside the SDK can be invisible to the loader.
- Audio masks use 1 for append, 2 for start and 4 for buffer release.
  `bound` marks observed bindings and `silent` identifies silent targets.
  Interpret first results only after the corresponding call returns.
  `first_present_id` locates each first observation on the presentation
  counter. A value of -1 means the observation is missing.
- Counts cover the whole process. Presentation, an accepted audio buffer
  or a successful start call alone cannot confirm visible or audible playback.

### Movie event diagnostics

In **Game log**, the `[player]` lines group the player's own activity into
video and audio input, output and format-change events. Use the same game
version and settings for comparisons. Leave the game open for about 20
seconds if it stays on a black screen, then close it normally.

- `media_types` counts observed audio and video MIME declarations. Only
  known codec labels are logged. `unseen` means the loader did not see a
  declaration. A label does not mean that decoding started.
- `queries`, `returned` and `rc` record requests for an event, completed
  requests and the latest return code. `events` counts non-null results
  with a zero return code. `changes` counts changes to the tracked identity.
- `links` and `waits` record membership in a wait set and calls waiting on
  that set. `signals` counts visible notifications. `wakes` counts calls
  that actually selected this event. `first` is the presentation count at
  the first such return, or -1 if none was observed.
- Each role tracks its most recent event. Internal calls can be invisible.
  `skipped`, `conflicts` or `ambiguous` indicate gaps in the observations.
  A wait on a shared set can end because of another event. Zero wakes alone
  cannot establish that a decoder failed.

The observer adds no waits, signals or decoding requests. It uses the existing
log writer and keeps a bounded number of samples.

### VP9 startup movies

Switch 1 Direct starts with the game's own movie player. If the first VP9
texture stalls with FA66F and AudioOut never starts, try Direct again on
the same host. BreRun checks the last complete game log before rotation.
It requires a matching host program ID, game build, texture mode, decoder
interface and graphics limit. Unknown hosts and logs without an ID start
with the native decoder. If a larger host played the movie between attempts,
BreRun also checks the preceding log for a match on the current budget.
A previous startup skip that acquired an output or reached end of stream
and repeatedly failed to start audio also qualifies on the same small budget.
A read error or a missing log keeps the normal path. No game ID, replacement
video, or manual setting is required.

At up to 64 MiB, the first confirmed hardware stall enables a second
hardware attempt with SDK output in RAM. Only a subsequent FA66F from
that path with stalled video and no audio start enables software decoding
on the next launch. A different host starts with the native decoder even
if its limit is identical.

The retry uses the FFmpeg VP9 decoder on the original compressed packets.
The original audio decoder, timestamps and player remain in control. The
decoder uses up to three threads for HD playback within the same bounded
render memory loan. On hosts without enough cores or worker support, it can
still decode synchronously. Input and texture upload can overlap. Output
timestamps come from decoded pictures, including those delayed until EOF.
The texture uploader reads the decoder planes directly and uses ARM NEON
to convert color. The log summarizes decode, color conversion and upload
times in microseconds. Playback may cost
more CPU time. The host's graphics limit stays unchanged.

In **Game log**, look for `VP9 software retry after hardware FA66F`,
`VP9 first software frame decoded` and `VP9 transfer texture delivered`.
The last message confirms a GPU copy. Verify playback and sound on the console.
The retry is retained for matching launches after a delivered frame with
playback activity. After confirmed playback, an out-of-memory error while decoding can
reduce the worker count on the same game build, host and graphics budget.
Other software failures and file errors cancel the retry. The decoder uses
reserved video memory for large VP9 work buffers during software playback.

Run `python3 tests/series_direct_media.py` for the local queue, memory,
texture and error tests. They simulate hardware calls. Verify playback and
audio separately on the console.

## Choosing a host

On a Switch 2 host, a gold gamepad badge recommends a Switch 1 host for
Switch 1 Direct. **A** still starts the game right away. A lock on a
Switch 2 game means it requires a Switch 2 host. To change hosts, close
the current game and hold **R** while opening another installed game.

**Graphics limit** shows the current host’s budget. **Last Direct graphics
peak** shows the highest sampled usage and the budget from the same
previous session. A reading of 88 / 320 MiB does not mean that 88 MiB
is the minimum for that game. Older runs can show a sample from the
game’s own log instead.

BreRun reuses the graphics readings from the overlay and frame counter.
The existing writer checks usage every two seconds, even with the overlay
off. Short spikes can go unobserved. Measurements update a peak in memory.
The writer alternates between two 104-byte files in the game’s data folder,
`direct-graphics.0` and `direct-graphics.1`. It saves changes at most once
every 30 seconds during play and on an orderly exit. A forced close can lose
the latest samples. These measurements do not append lines to the log.

### If the screen stays black but the overlay works

**Video did not start** can appear when a VP9 decoder reports an error,
video output stalls and accepted audio buffers never start playing. BreRun
waits for at least eight seconds of repeated observations while the game
keeps presenting frames. **Graphics allocation failed** is a separate
warning for a refused allocation at the host limit that persists during play.
The bar shows how much of the host’s graphics pool is in use. A nearly full
bar alone cannot identify the cause of a video problem.

Tap the warning to restore the usual overlay. Press **+** and **−** together
to see the warning in the overlay menu while the problem persists. Playback
recovery clears the video warning. BreRun will leave the game running.
To retry, close the current game when it is safe to do so and hold **R**
while starting another installed game. Open BreRun again. If the graphics
pool was nearly full, try a host with a higher **Graphics limit**.

A separate message appears only when a final graphics pool allocation
failed with the host at its limit and the runtime reported a fatal error
within five seconds without another frame or successful pool allocation.
A high peak, a black screen or a failed video decode alone cannot trigger
the message. BreRun can return to the library during startup. After a game
takes control, it shares the host process. If the system closes that process,
reopen BreRun to see the report once. A forced termination may also prevent
the report from being saved.

### Auto after a graphics memory failure

In **Direct performance**, **Auto** checks the last valid graphics record
when the game loads its main module. If that record confirms a fatal
graphics allocation failure for this exact title and build, a host with
the same or a smaller graphics budget will request handheld mode for
that session. This can reduce render target sizes in games that adapt to
handheld mode. A confirmed VP9 stall with at most 4 MiB of remaining
graphics space can also trigger handheld mode on the same budget. This
requires a decoder error, sustained missing video output, audio waiting
to start and continued frame submissions. The graphics record stores the
stall separately from a fatal allocation error. The television stays
connected. A larger host budget, a
different build or a newer normal session restores the game defaults.

Look for `[graphics] Auto: handheld` in **Game log**. This adjustment does
not allocate extra scaling buffers, raise clocks or change save slots.
In-game graphics edits during this fallback are temporary. To keep manual
choices, select **Custom** before launch. **Try safe settings once** still
takes priority. LayeredFS and Switch 2 Direct keep their own settings.
