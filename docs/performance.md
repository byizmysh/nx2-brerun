# Direct performance and monitoring

Open **Global settings → Direct** to choose how Switch 1 and Switch 2 Direct games start. **In-game menu** defaults to **On** and **Performance HUD** defaults to **Off**. You can open the menu without showing metrics during play. Use **Direct performance** in a game's **Performance & display** settings for tuning.

- **A** cycles a value. **Y** resets the highlighted setting. **Reset performance** restores every tuning control for this game while preserving the overlay choice, language, slots, mods and DLC.
- Press **X** to save and go back. Press **B** to review unsaved changes.
- Settings take effect on the next Direct launch. They do not configure LayeredFS.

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
