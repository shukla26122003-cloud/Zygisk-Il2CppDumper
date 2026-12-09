#!/bin/sh
# Desktop tests of the parts that do not need a phone: config, writers, ELF/TypeInfo scan, memory dump helpers,
# companion, IDA/Ghidra scripts. The companion test writes to /data/adb/il2cppdumper, so run as root (CI: sudo).
set -e
cd "$(dirname "$0")"
SRC=../../module/src/main/cpp
OUT=${TMPDIR:-/tmp}/ofx_dumper_tests
mkdir -p "$OUT"
FLAGS="-std=c++20 -O1 -Wall -Wextra -Werror -fno-exceptions -I$SRC"
g++ $FLAGS writer_test.cpp $SRC/dump_writer.cpp -o "$OUT/writer_test"
g++ $FLAGS memdump_test.cpp $SRC/memdump.cpp $SRC/libinfo.cpp $SRC/dump_writer.cpp -ldl -o "$OUT/memdump_test"
g++ $FLAGS unit_test.cpp $SRC/config.cpp $SRC/fsutil.cpp $SRC/libinfo.cpp $SRC/dump_writer.cpp -ldl -o "$OUT/unit_test"
g++ $FLAGS companion_test.cpp $SRC/companion.cpp $SRC/config.cpp $SRC/fsutil.cpp -lpthread -o "$OUT/companion_test"
"$OUT/writer_test"
"$OUT/memdump_test"
"$OUT/unit_test"
"$OUT/companion_test"
python3 test_tools.py
rm -rf /data/adb/il2cppdumper
echo "host tests passed"
