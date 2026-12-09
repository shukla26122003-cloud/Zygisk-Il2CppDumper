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

## Update 19:xx — first device dump (dump_2.cs / script_2.json, FF MAX 2.133.1)
- Module ran on the phone. dump_2.cs == dump_1.cs except VA (load address); build-id 9c0cfe306f427e2068a0ca80e0ecf11375106e3c.
- TypeInfo scan: 2911 hits. GameFacade = 0xAD68E18 (matches the user's offsets file, found by the scan this time).
  2820 hits are exactly Il2CppInspector slots (713 of them differ only in naming: nested, generic definition, C# alias).
  91 hits were il2cpp_defaults (0xb0ff518..) -> wrong for 13 corlib types. Fixed: keep_main_region() (largest group,
  64 KB gap), tested on the real hits (fixture). Nested TypeInfo names now Namespace.Outer.Inner.
- OffsetUpdater on dump_2 + script_2 alone: 76 OK + 7 MANUAL; match vs old baseline: 76 EXACT, 0 changed.
