# HANDOFF — menu dumper (branch menu-dumper), 2026-12-09

Request: Zygisk il2cpp dumper with a menu, full dump to /sdcard/Download/dumps-zygisk, plus a script for quick
offset updates (feeds OffsetUpdater / APP-MAKE).

Measured (desktop + CI):
- Writer re-wrote the user's real dump_1.cs (MAX INDIA 2.133.1, 43,956 classes): byte-identical except null method
  pointers, now "RVA: -1 Offset: -1 VA: -1".
- That dump.cs + generated script.json alone in OffsetUpdater: resolve 76 OK + 7 MANUAL (GameFacade_TypeInfo taken
  from TypeInfoPointers; the value 0xAD68E18 was inserted by the test, not scanned); match vs old baseline 76 EXACT.
- tests/host: writer 7, unit 23, companion 11 checks pass (also in CI). CI run 48303854989: NDK build OK, 4 ABIs,
  zygisk_module_entry + zygisk_companion_entry exported.

NOT verified (needs a phone):
- module loads under Magisk / KernelSU+ZygiskNext; companion answers; Free Fire starts with it.
- TypeInfo scan on the real game: does GameFacade's slot hold the class pointer in the lobby, and is 0xAD68E18 found?
- root copy to /storage/emulated/0/Download (FUSE) vs fallback /data/media/0/Download; files visible in a file manager.
- WebUI (ksu.exec bridge) and action.sh volume keys on a device.

Next verifiable step: flash, open FF MAX to the lobby, press Dump now, then in APP-MAKE run Capture with the new
dump.cs + script.json and the current offsets: expect 76 OK incl. GameFacade (TypeInfo 0xAD68E18).
