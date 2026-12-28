# Fixes to Apple's firmware

A fix makes the iPod do what Apple meant, correctly or faster. A change to how
the iPod looks or behaves is not a fix. It gets its own extension.

A fix to Apple's firmware goes in the core or in the
[Firmware Fixes](https://github.com/RepriseOS/extensions/tree/main/extensions/firmware-fixes)
extension.

The core keeps a fix in three cases:

- Only the core can make it. Examples are the boot, the recovery screen, the
  [memory rules](memory.md) that run before extensions start, and the words
  the core patches for its own hooks.
- RepriseOS makes a stock bug worse or fatal. Examples are the player's
  current item after a game, and the SysInfoExtended buffer that codec entries
  outgrow.
- The bug is in RepriseOS's own code.

Every other fix goes into Firmware Fixes. These are stock bugs, slowdowns and
display glitches that Apple's firmware shows on its own. Its fixes have no
switches of their own. Settings > Extensions turns the whole package off. A fix
binds its hooks through named sites in `core/runtime/hooks/site_table.inc`.
