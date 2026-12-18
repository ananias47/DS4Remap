# DS5Remap / DS4Remap — by ANANIAS47

Version **47.7.2**.

Per-game button remapping for the **DualSense** on a jailbroken **PS5** (DS5Remap) and the **DualShock 4** on a jailbroken **PS4** (DS4Remap). A payload plus a web portal you open on your phone: pick a game, choose what each button does, save. The layout applies automatically whenever that game runs. One codebase builds both; the portal, layout files and shortcuts are identical on the two consoles.

Derived from [PuckbridgePS5](https://github.com/ThisIsAkill/PuckbridgePS5) (GPL-3.0), which is built on [Ghostcontrol](https://github.com/StonedModder/Ghostcontrol-PS5-USB-Controller-Patcher) by StonedModder and the game bridge from [PoorDS4](https://github.com/ItsBlurf/PoorDS4) by ItsBlurf. All Steam Controller, USB controller and hand-off code was removed.

> Not affiliated with Sony. For use with games you own. **Back up your saves first**: the payload hooks the game's controller reads.

## What it does

- Any button to any other button, to several buttons at once, to up to four buttons **one after another** (with a delay you set, default 50 ms; useful for games that miss buttons pressed in the same instant), or switched off. A quick tap always plays the whole sequence, and an optional **minimum press time** (HOLD_MS) keeps multi-button presses down long enough for the game to see them. L2/R2 can become buttons and the other way round.
- **Swap presets** next to "Swap X and O": one-tap R1⇄L2, R2⇄L2, R1⇄L1, R2⇄L1.
- Swap the sticks, invert the Y axis of either stick, turn off the touchpad (touch and swipes; `TOUCH_OFF=1`).
- **Copy from another layout**: a new layout starts **fresh** (identity) unless you use **Copy buttons from another layout** to start it from any existing one, then adjust and save.
- Up to four named layouts per game (by title id), plus "All games" layouts used when a game has none. The **★ main** layout is the one in use; switch it in the portal (Remap page or the drop-down on the game's card) and it applies at once, even mid-game, with a console message.
- **Layout per player (co-op):** give each player their own layout of a game. Players are told apart by the PS user they play as, so each needs their own user (or a guest) on the console. Anyone without an assigned layout plays with normal buttons.
- **One controller at a time:** when co-op is off and two controllers are connected, the remap and the shortcuts apply only to the **first controller** seen — the second one keeps normal buttons.
- **Backup & restore:** save all layouts, main-layout choices, co-op players and shortcuts into one `.dsremap` file, and load them back later or on another console.
- **Shortcut to switch to the next layout while playing:** hold **R1 + OPTIONS** (default) for about one second. The game's next layout becomes main and a console message shows its name (e.g. "Racing (2/3)").
- **Shortcut to switch the remap on or off while playing:** hold **R3 + R1 + R2** (default) for about one second. A console message confirms it, and the game does not see those presses.
- **Controller shortcuts toggle** (Settings): turn the two shortcuts off to control on/off only from the portal. The remap itself stays on.
- **Main on/off** lives in **Settings → "…on/off"**. It must be on for remapping to work; when off, nothing is changed in any game.
- **Currently playing** is shown above the game image in the portal.
- **Games** page: every installed game with its cover; tap **Create layout** or **Edit layout** to set it up. Icons in the portal are the controller's own buttons; no setup menus on the console.
- **English or Greek (Ελληνικά)**: switch with the EN/ΕΛ button or Settings → Language. Saved on the console, so it applies to every device and to the in-game messages too. On PS4 every label and message says "DualShock 4"; on PS5, "DualSense".
- On start a console message shows the version and the portal address (`http://<console IP>:8090`).
- A home-screen icon (PS5 **Media** tab) opens the portal in the console browser. It is metadata only; no code runs from it.

## Quick start — PS5 (DS5Remap)

1. Jailbreak the PS5 and start its ELF loader, then send the payload:
   ```sh
   nc -w 5 <PS5_IP> 9021 < ds5remap.elf
   ```
2. Open `http://<PS5_IP>:8090` on a phone or PC on the same network.
3. Start a game. About two seconds after it loads, the payload attaches to it.
4. In the portal pick the game, set the buttons, press **Save layout**. It applies within a second.

Tested firmware: **13.60**. The portal has no password; anyone on your network can open it.

## Quick start — PS4 (DS4Remap)

The same portal, layouts and shortcuts. On PS4 the in-game part is a **plugin** (`ds4remap.prx`) loaded by **nexHEN** or **GoldHEN**; the portal payload (`ds4remap.elf`) installs it for you.

1. In your HEN, make sure **plugins** and the **BinLoader / ELF loader** are on.
2. Send the ELF loader, then DS4Remap to it (from a PC or Termux):
   ```sh
   nc -q0 <PS4_IP> 9090 < elfldr-ps4.bin
   nc -q0 <PS4_IP> 9021 < ds4remap.elf
   ```
3. A PS4 message shows the portal address. The first time it also says the game plugin was installed: it copies `ds4remap.prx` into your HEN's plugins folder and lists it under `[default]` in `plugins.ini` (your original file is kept as a `.bak`; other plugins and title sections are left as they are).
4. Start (or restart) a game. A PS4 message shows which layout is in use.

The plugin reads the layout files directly, so layouts keep working in games even when the portal payload is not running; you only need the portal to change them. After a full shutdown, run the jailbreak and step 2 again (Rest Mode keeps it running). Tested firmware: **12.52**.

## Layout files

Profiles are plain text in `/data/ghostpad/dsremap/<TITLE_ID>.ini` (or `default.ini`):

```
CROSS=CIRCLE
CIRCLE=CROSS
L1=L2
R3=NONE
SQUARE=TRIANGLE+CIRCLE
R1=L1>L2
SEQ_MS=50
HOLD_MS=80
SWAP_STICKS=1
INVERT_RY=1
```

Extra layouts are `<TITLE_ID>-2.ini` … `-4.ini`; an optional first line `#NAME=Racing` names one. Which layout is main is kept in `/data/ghostpad/dsremap/active.txt` (`PPSA01234=2`). Co-op per-user records and settings live beside them; settings are in `/data/ghostpad/ds_settings.ini` (`DS_REMAP`, `DS_COMBO`, `DS_COMBO_LAYOUT`, `DS_COMBO_ON`).

Buttons: `CROSS CIRCLE SQUARE TRIANGLE L1 R1 L2 R2 L3 R3 UP DOWN LEFT RIGHT SHARE OPTIONS TOUCHPAD`. The PS button cannot be remapped (the system handles it).

## Limits

- The hook is well tested on a few games only. If a game will not attach, the portal's Help page shows why.
- Remapping happens in the game's pad reads, so it does not affect the home screen or system menus.
- Games that read the pad some other way than `scePadRead*` are not affected.
- PS2-on-PS4 classics are skipped (the PS4 kernel does not let the plugin reach the emulator's threads safely).

## Building

PS5:
```sh
export PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk
cd payload && make        # writes ds5remap.elf
```

PS4:
```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
export GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
export PS4_PAYLOAD_SDK=/path/to/ps4-payload-sdk
cd ps4/plugin  && make && make nx    # ds4remap.prx (GoldHEN + nexHEN variants)
cd ../portal   && make               # ds4remap.elf (embeds the plugin)
```

The portal is `payload/web/index.html`; `python3 gen_html.py` embeds it (run by `make`). The PS4 portal shares `payload/webui.c`, the page and the layout code.

| File | What it does |
|---|---|
| `payload/ds_main.c` | Entry point, logging, start-up message with version and IP |
| `payload/tile.c`, `payload/assets/` | Home screen icon |
| `payload/netinfo.c` | The console's LAN address |
| `payload/version.h` | Version shown on the console and in the portal (`APP_NAME`) |
| `payload/lang.h` | UI strings and controller name (`CTRL_NAME`: DualSense / DualShock 4) |
| `payload/game_title.c` | Which game is running |
| `payload/game_hooks.c` | Attaches to the game, applies the layout, times the shortcuts, co-op |
| `payload/ds_remap.c` | Layout files and parsing |
| `payload/webui.c`, `payload/web/` | The portal (shared by PS4 and PS5) |
| `payload/bridge/wireless_ds4.c` | In-game hook + injected stub (PoorDS4 bridge, PS5) |
| `payload/bridge_probe.c` | Read-only compatibility check shown on the Help page |
| `ps4/plugin/` | PS4 plugin (`ds4remap.prx`); `include/remap_core.h` is generated from the PS5 remap by `ps4/tools/gen_remap_core.py` |
| `ps4/portal/` | PS4 portal payload (`ds4remap.elf`); embeds the plugin and shares the portal code |

See [CHANGELOG.md](CHANGELOG.md) for what changed between versions.

## License

GPL-3.0-or-later, like upstream. See [LICENSE](LICENSE). Button icons: Xelu's Free Controller Prompts (CC0).
