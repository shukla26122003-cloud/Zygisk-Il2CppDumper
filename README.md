# Zygisk-Il2CppDumper (menu)

Fork of Perfare's Zygisk-Il2CppDumper. No rebuild per game: pick games in a menu, the dump lands in
`Download/dumps-zygisk/<package>/<versionName>_<versionCode>_<time>/`.

## What it writes

| file | content |
|---|---|
| `dump.cs` | same layout as the original runtime dump (OffsetUpdater reads it as a runtime dump); the RVA line also has the file offset: `// RVA: 0x.. Offset: 0x.. VA: 0x..`. Methods without code: `// RVA: -1 Offset: -1 VA: -1` |
| `script.json` | `ScriptMethod` (Address, Rva, Offset, Name `Type::Method`, Signature, TypeName) like a runtime script_1.json, plus `TypeInfoPointers` (Address, Name, Type, DotNetType) like Il2CppInspector |
| `info.txt` | result, library path, GNU build-id, base, counts, TypeInfo slots found, seconds |

TypeInfo addresses are found by scanning the il2cpp library's writable segments for pointers to type definitions.
Only slots the game has already used hold that pointer, so dump in the lobby ("Dump now") for the most coverage.
A class found in more than one slot is listed with every address (OffsetUpdater then treats it as ambiguous).

## Menu

- KernelSU / APatch / MMRL: open the module's WebUI. Tick games, change settings, "Dump now", see saved dumps and the log.
- Magisk: the module's Action button opens a volume-key menu (Vol- next, Vol+ choose).
- By hand: `/data/adb/il2cppdumper/config.conf`

```
package=com.dts.freefiremax     # repeat for more games
auto_dump=1                     # dump on every game start
delay=20                        # seconds after the il2cpp VM is ready
script=1                        # write script.json
typeinfo=1                      # TypeInfo scan
wait_lib=60                     # seconds to wait for the library
lib=libil2cpp.so
out_dir=/storage/emulated/0/Download/dumps-zygisk
```

`echo 1 > /data/adb/il2cppdumper/trigger/<package>` = "Dump now" (the game must be running).
Status: `/data/adb/il2cppdumper/status/<package>`, log: `/data/adb/il2cppdumper/log.txt`, game side: logcat tag `Il2CppDumper`.

## How it works

- `preAppSpecialize`: asks the root companion whether the starting app is a target (and gets the config); other apps
  unload the module at once.
- Game thread: waits for the library and the VM, dumps into the game's own `files/il2cppdumper/out/<time>/`, writes
  `DONE` last, then polls for a "Dump now" file.
- Companion (root) watcher, while the game process lives: copies finished folders to the output folder (through
  `/data/media/0/...` with Download's owner and label if root cannot write the FUSE path), removes them from the game's
  folder, passes "Dump now" requests in, keeps the status file.

## Build

GitHub Actions builds on every push (host tests first, then the module zip as an artifact). Locally:
`sudo sh tests/host/run.sh` and `./gradlew :module:assembleRelease` (zip in `out/`).

---

# Zygisk-Il2CppDumper
Il2CppDumper with Zygisk, dump il2cpp data at runtime, can bypass protection, encryption and obfuscation.

中文说明请戳[这里](README.zh-CN.md)

## How to use
1. Install [Magisk](https://github.com/topjohnwu/Magisk) v24 or later and enable Zygisk
2. Build module
   - GitHub Actions
      1. Fork this repo
      2. Go to the **Actions** tab in your forked repo
      3. In the left sidebar, click the **Build** workflow.
      4. Above the list of workflow runs, select **Run workflow**
      5. Input the game package name and click **Run workflow**
      6. Wait for the action to complete and download the artifact
   - Android Studio
      1. Download the source code
      2. Edit `game.h`, modify `GamePackageName` to the game package name
      3. Use Android Studio to run the gradle task `:module:assembleRelease` to compile, the zip package will be generated in the `out` folder
3. Install module in Magisk
4. Start the game, `dump.cs` will be generated in the `/data/data/GamePackageName/files/` directory