# Direct performance and monitoring

Open **Global settings → Direct** to choose how Switch 1 and Switch 2 Direct games start. **In-game menu** defaults to **On** and **Performance HUD** defaults to **Off**. You can open the menu without showing metrics during play. Use **Direct performance** in a game's **Performance & display** settings for tuning.

- **A** cycles a value. **Y** resets the highlighted setting. **Reset performance** restores every tuning control for this game while preserving the overlay choice, language, slots, mods and DLC.
- Press **X** to save from Direct performance or Performance & display. **B** returns from Direct performance with your edits intact. Press **B** again to review unsaved changes.
- Settings take effect on the next Direct launch. They do not configure LayeredFS.

## Handheld with a charger

In **Direct performance → Custom**, set **Charging limit** to request 30, 40, 60 or 120 FPS in handheld mode with a supported charger. Switch 1 Direct also offers **Charging resolution** for games that accept a 3D resolution request. Each setting can independently inherit the normal handheld choice. Press **Y** on either row to restore inheritance.

BreRun selects a profile at launch. During play, both Direct engines wait for two matching readings at least two seconds apart before changing a limit. Allow a few seconds for the change. The docked limit takes priority when the game reports docked mode. If power information is unavailable, the normal handheld settings apply. BreRun checks charger status in the background only for games with a charging override.

Only the separate FPS limits switch during play. Restart to apply changes to a startup preset, rendering resolution or buffers. A forced Switch 1 FPS setting takes priority over these limits.

Open **Last Direct run** to compare **Requested** with the **Active limiter** and the reported display rate. **Restart required** flags differences in startup settings. The game can run below the active cap. The output surface cannot confirm the internal rendering resolution. At 40 FPS, a fixed 120 Hz display allows three refreshes per frame, while 60 Hz produces uneven spacing. If no display reading arrives, the rate stays unconfirmed. Switching power profiles never requests a display refresh change.

On Switch 2 Direct, leave **Native NVN** off and enable the in-game menu or HUD for the limiter. The charging options do not request changes to system clocks or voltage.

## Overlay controls

1. For a single game, open **Y → Performance & display**. Select **In-game menu** or **Performance HUD**. **A** toggles the setting, left disables it and right enables it. **Y** restores the global choice for that row. **L/R** on the HUD row changes the preset even when metrics are hidden. **X** saves and returns.
2. **Global settings → Menu layout** selects **Left sidebar** or **Full screen**. With **Remember HUD view** enabled, each game remembers its display mode and layout. The launch switches stay independent of this preference. An existing preset is kept when updating. To show it automatically, turn on **Performance HUD**.
3. With **In-game menu** enabled, press **+** and **−** together to open or close the menu. BreRun briefly holds the first button for up to 45 ms to recognize the shortcut and consumes both buttons until release. Use the D-pad and **A**, or tap a row and lift your finger. On Switch 1 you can also swipe to scroll. **B** returns.
4. **Performance HUD** in the menu toggles metrics for this session. Open **Overlay settings** to adjust the view. **Display mode** cycles through FPS, Compact, Graphs and Full. **Position** changes the corner. **Menu layout** switches between the sidebar and the full menu.
5. **Opacity** controls the panel background only. Choose 25%, 50%, 75% (default) or Solid. Drivers without suitable texture support use a solid background. The settings menu always stays opaque.
6. **Graphics → Console mode** lets the game see System, Handheld or Docked. Some games check their mode only at startup. The physical display connection and system clocks stay unchanged. An amber triangle marks experimental settings.
7. **IPS patches** appears when matching Direct patches are available. Changes apply at the next launch. See [Direct game mods](direct-mods.md) for import and grouping.
8. Press **Y** or tap **Defaults** to restore Graphs, the top left corner, 75% opacity, the launch layout and default frame timing and console mode. Patches, mods and saves remain unchanged. Other Switch 1 tuning options have their own controls.

Both engines use the same proportions. The sidebar takes about 35% of the screen width. Graphs shows 30 seconds of FPS history. Full includes the graphs and adds resolution and memory details. At 16:9 both views take about 23% of the width, with heights of 36% and 49% respectively. The panel, menu and touch targets scale to the game window. If the graphics driver cannot scale a texture, the overlay uses its native drawing size.

## Switch 2 Direct

Leave **Native NVN** off to use the overlay. The game continues running with the menu open. Pause it first if needed. BreRun uses the game’s touchscreen samples when available. It can also request samples from the SDK during controller polling. Use the controller if the SDK lacks touch support.

**Compact data** switches between process memory and the graphics pool. **Game buffer** reports the visible part of the presentation buffer. **System display** reports the system resolution at launch. Docking after launch can change the video output. FPS is green at 50 or above, amber at 25–49 and red below 25.

**Graphics → Frame limit** caps presentation at 30, 40, 60, 90 or 120 FPS. Off leaves timing to the game. A cap cannot raise the frame rate. The game controls its active buffers and display interval throughout play. BreRun no longer offers live **Buffering** or **Frame interval** changes because switching them while images are in use can disrupt presentation.

If the full menu allocation fails, BreRun tries a small panel only when you enabled the HUD at launch. Busy frames and unsupported output formats are skipped. The menu requires standard Npad controls and a supported display surface. A log entry for the first panel submission records a request to the graphics driver. Only a visual check confirms the panel was visible.

**Unlocked** requests an unrestricted present interval. The game may still cap its frame rate, and some games may run too fast. **CPU boost** requests faster module loading, then restores normal performance before gameplay. Unsupported requests leave the default in place.

## Menu shortcut for both Direct modes

Open **Global settings → Direct → Menu shortcut**. Use **Left** and **Right** to select a shortcut and save the change. It takes effect on the next launch. **In-game menu** must be enabled. The HUD can stay hidden.

The default uses **+** and **−** together and preserves existing custom bindings in Switch 1 Direct. Choose the one-second hold to avoid accidental presses, or select **ZL + ZR + Down** or **L + Up + Right Stick click** to leave **+** and **−** free for the game. Another preset enables both the original pair and the right stick shortcut. Use **B** to go back and close the menu.

## Switch 1 Direct

Use the configured shortcut to open the menu. Rendering pauses while it is open. Changing layouts briefly resumes rendering to clear the previous menu. Switch 1 can remember per-game panel and performance choices. The global menu layout stays unchanged. Use the D-pad and **A** to change a setting. Press **B** to go back. Frame pacing, VRR and FSR can require this engine even with the panel hidden.

Use **Panel metrics** to choose individual counters and graphs. **Graphics** groups frame rate, filtering and performance options. Tuning includes handheld or docked rendering, a 120 Hz request, VRR, sustained CPU boost, docked performance on a charger, FSR 1, CPU core availability and compatibility memory. The game, system and display determine the actual result. A 120 Hz screen does not imply 120 FPS. Sustained CPU boost may reduce GPU performance. FSR and higher compatibility memory limits may leave less memory for the game.

Start with defaults. Change one item at a time and reset it if a game stalls or runs too fast.

## Diagnosing a black screen or uneven motion

Open **Performance HUD → Full** in a Direct game. The graph shows 30 seconds of FPS history. The two readings below it cover the latest 10 seconds of observed frame submissions.

- **P95** is the interval at or below which 95% of frames arrived. A steady 60 FPS usually gives about 17 ms. A steady 30 FPS gives about 33 ms.
- **Slow / 10s** counts intervals longer than twice the median for that game during the same window. A higher count with steady average FPS suggests uneven frame delivery.

The values update about twice per second. The histogram groups intervals of 256 ms and longer in its last bin. A pause over three seconds resets the sample window. The numbers describe presentation calls. A game can still submit black frames.

For one problem launch, open the game's **Diagnostics → Detailed Direct report**, then launch in Direct. Return to **Diagnostics → Game log** and look for `[graphics]`. The ring holds the latest 16 observed graphics events in memory. Detailed reporting can record a five-second gap, a checkpoint around twelve seconds and a final summary. A gap can also occur while loading or suspended. Without detailed reporting, only a detected initialization failure or fault triggers this trace. No per-frame file writes are required. A sudden process exit can prevent the last report from reaching the card. Native presentation paths that bypass observation may have no metrics.

For Switch 1 Direct, see [Auto after a graphics memory failure](switch1-direct.md#auto-after-a-graphics-memory-failure).

## Last Direct run

Open Performance and press ZR after a measured Direct session. The observed display rate is shown only when the runtime receives it from the display service. The frame limit, the display rate and the P95 interval between presentation calls measure different things. BreRun only suggests trying 40 FPS for an eligible game revision on a reported 120 Hz display. Suggestions never raise clocks automatically.

Press R for RomFS throughput, pauses of at least 50 ms, read errors and shader translation lookups. Throughput includes time spent decoding or composing data. Native paths that bypass the translation pack have no pack statistics. Compare the same scene twice on the same host with the same game revision, display mode and profile. A repeat run does not establish whether the entire cache was warm. If either run has a failed or short RomFS read, BreRun skips the comparison. Check the game files and storage or network connection before adjusting frame limits.

In the Full HUD the last row shows battery level, system-reported case temperature in Celsius and active RomFS throughput. USB means the power service reported a connected charger. BAT means battery power. PWR means the power source is unknown. A dash indicates an unavailable reading. Outside a measurement the background writer polls the battery and temperature on demand at most once every ten seconds. There are no sensor calls on the rendering thread.

### Direct memory diagnostics

Switch 2 Direct checks the temporary memory needed to prepare the game modules. With automatic memory settings, a later launch on the same host can reuse **8 MiB** of the temporary copy allowance. This requires actual allocator readings, at least 12 seconds of activity, 180 frame samples, recorded reads and no reported read errors. A qualifying run needs at least 128 MiB free before the reduction or 120 MiB with it. The reduction never stacks. Both checkpoints must be intact and consecutive. If a write is interrupted, the last readable report remains available in Diagnostics and the next launch keeps the normal allowance. Larger modules are checked again before decoding. Manual budgets and memory learning keep their own rules.

The log reports a sampled peak and the smallest free amount observed in the loader heap. Short peaks between samples may be missed. A resource limit on a mapping request can be temporary. The mapping summary counts refusals including retries and measures the interval to the next successful mapping by the process. Another thread may have mapped a different range. The interval does not establish how long a frame took or whether the original request eventually succeeded.

Switch 1 Direct has a separate graphics reserve. When it is used, the log reports active and peak occupancy, the largest request, and the largest contiguous free block in 64 KiB pages. Peak occupancy includes pages held while the driver checks a request. The reserve is separate from the host graphics limit.

### Measure 30 s

In a supported Direct game, open the in-game menu with **+ and −** and choose **Measure 30 s → Start**. Play through a scene for 30 seconds, then reopen that page. Run the same scene again to compare **Previous** and **Latest**. **Cancel test** discards the current sample. Completed samples stay in memory for this session only.

The timer skips the BreRun menu and gaps over three seconds without observed frames. It cannot recognize a game's own pause screen if frames keep arriving. FPS and P95 describe presentation calls. P95 is the frame interval at or below which 95 percent of the observed intervals fell. A value over 500 ms is grouped into the last bin. Neither metric proves that an image was visible.

Free RAM and graphics memory are the lowest observed headroom during background samples. Storage figures show mean read time and the number of reads taking at least 50 ms. Shader hits are the share of observed cache lookups that succeeded. Missing readings are shown as dashes. Suggestions never change settings. The Switch 1 resolution suggestion applies only when the game supports a resolution override.

### Battery trend

In **Full**, the battery column can show estimated time left. It needs at least two minutes of continuous readings and a measurable charge drop. Plugging in, gaining charge or a long pause resets the estimate. On Switch 1, **Plug in** takes priority when Docked speeds is waiting for a charger.

**Measure 30 s** requests a more precise battery reading every two seconds in the existing background worker. **Battery use** compares estimated percentage points per hour in the two samples. A dash means the device did not provide a sufficiently precise, uninterrupted discharge sample. A change in charging state, sleep or a menu pause invalidates the short battery comparison. Case temperature is sampled at most once every ten seconds. Charging limits are not measurements of actual power, so the HUD does not display watts.
