# Changelog

All notable changes to DS5Remap (PS5) and DS4Remap (PS4). Both consoles share one
version number and are released together. Dates are approximate.

## 47.7.2

- **DS4Remap firmware compatibility (9.00, 12.52, 14.04).** One `ds4remap.elf` carries
  both plugin builds and installs the right one for whichever HEN is on the console:
  the GoldHEN build (used on 9.00 / 12.52) and the nexHEN build (used on 14.04). The
  plugin uses no hardcoded kernel offsets and resolves `scePadGetHandle` / `libSceNet`
  at run time, so its import set stays stable across firmwares. The GoldHEN-only
  injection syscall is now attempted only when `/data/GoldHEN` is present, so it is
  never called on a nexHEN-only console (14.04). (PS5 build unchanged; rebuilt for
  version parity.)

## 47.7.1

- **Fix (PS4 + PS5): the on/off shortcut now works with more than one controller.**
  With two controllers connected, a second pad was resetting the shortcut's hold
  timer every frame, so the combo never completed. The remap and the shortcuts now
  lock onto the first controller seen (when co-op is off).
- **One controller at a time (PS4 + PS5):** when co-op is off, custom buttons apply
  only to the first controller, not to every connected pad. The second controller
  keeps normal buttons.
- **New Settings toggle "Use controller shortcuts" (PS4 + PS5):** turn the two
  in-game shortcuts off to switch the remap on/off only from the portal. The remap
  itself stays on. Saved as `DS_COMBO_ON`.
- Co-op (layout per player) is unchanged: there every controller is handled per
  player as before.

## 47.7.0

- **Main on/off moved to Settings** (its own card, with a note that it must be on
  for remapping to work). Full English/Greek translation checked.
- PS4 brought in line with PS5 for all shared portal changes.

## 47.6.6

- **Fix (PS5): games no longer crash on launch.** The injected in-game stub was
  built with SSE, so the compiler stored small constants as 16-byte vector values
  loaded from the payload's read-only data. Once the stub was copied into the game
  that reference pointed outside the copied region and the game's main thread
  faulted (SIGSEGV). The stub is now built with `-mgeneral-regs-only`, so it is
  fully self-contained. (PS4 uses a different in-process plugin and was unaffected.)

## 47.6.x

- **Backup & restore:** download all layouts, main-layout choices, co-op players
  and shortcuts to one `.dsremap` file, and restore from it (PS4 + PS5).
- **Layout per player (co-op) ported to PS4** (it existed only on PS5): shows the
  console's user accounts and lets you assign a layout per user.
- **Controller naming:** everything says "DualShock 4" on PS4 and "DualSense" on
  PS5, in every menu, both languages and all in-game messages.
- **On/off in-game message** on both consoles when the remap is switched on or off.
- **Swap presets** next to "Swap X and O": R1⇄L2, R2⇄L2, R1⇄L1, R2⇄L1 (as text).
- **New layout starts fresh** (identity) instead of copying the current one, unless
  you use "Copy buttons from another layout".
- **"Currently playing"** label above the game image in the portal.
- No message is shown when a game has no custom layout.

## 47.5.0

- **Renamed the PS4 build to DS4Remap** (the PS5 build stays DS5Remap).
- **PS2 classics on PS4 are skipped cleanly** — no long wait and no error popups.
  The PS4 kernel does not allow the plugin to reach the emulator's threads safely,
  so those titles are passed over.

## 47.1.1

- Baseline: per-game DualSense remapping for PS5, with the web portal, named
  layouts, "All games" fallback, the two in-game shortcuts, the home-screen icon
  and English/Greek. PS4 (GoldHEN/nexHEN) support via the shared portal and plugin.
