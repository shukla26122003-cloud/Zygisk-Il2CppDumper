#!/system/bin/sh
# Volume-key menu (Magisk / KernelSU "Action" button). Vol- = next, Vol+ = choose.
ROOT=/data/adb/il2cppdumper
CONF=$ROOT/config.conf
mkdir -p $ROOT/trigger $ROOT/status
[ -f $CONF ] || touch $CONF

get() { grep -m1 "^$1=" $CONF 2>/dev/null | cut -d= -f2-; }
set_key() {
  grep -v "^$1=" $CONF > $CONF.tmp 2>/dev/null
  echo "$1=$2" >> $CONF.tmp && mv $CONF.tmp $CONF
}
targets() { grep '^package=' $CONF | cut -d= -f2-; }
valid_pkg() { echo "$1" | grep -qE '^[A-Za-z0-9_.]+$'; }

key() {
  while true; do
    ev=$(getevent -qlc 1 2>/dev/null)
    case "$ev" in
      *KEY_VOLUMEUP*DOWN*) echo up; return ;;
      *KEY_VOLUMEDOWN*DOWN*) echo down; return ;;
    esac
  done
}

# choose "title" item1 item2 ... -> prints the chosen index (0-based)
choose() {
  title=$1; shift
  n=$#; i=0
  while true; do
    eval "cur=\${$((i + 1))}"
    echo "[$title] $((i + 1))/$n: $cur   (Vol- next, Vol+ choose)"
    if [ "$(key)" = up ]; then CHOSEN=$i; return; fi
    i=$(( (i + 1) % n ))
  done
}

unity_apps() {
  for f in /data/app/*/*/lib/*/libil2cpp.so /data/app/*/lib/*/libil2cpp.so; do
    [ -f "$f" ] || continue
    echo "$f" | sed -E 's#.*/([A-Za-z][A-Za-z0-9_.]*)-[^/]*/lib/.*#\1#'
  done | sort -u
}

dump_now() {
  set -- $(targets)
  [ $# -eq 0 ] && { echo "No target game. Add one first."; return; }
  if [ $# -eq 1 ]; then p=$1; else choose "Dump which game" "$@"; eval "p=\${$((CHOSEN + 1))}"; fi
  if ! pidof "$p" >/dev/null 2>&1; then
    echo "$p is not running. Open the game (reach the lobby), then press Dump now again."
    return
  fi
  echo 1 > $ROOT/trigger/$p
  echo "Dump requested for $p. Waiting for it..."
  for i in $(seq 1 120); do
    st=$(grep -m1 '^state=' $ROOT/status/$p 2>/dev/null | cut -d= -f2)
    t=$(grep -m1 '^time=' $ROOT/status/$p 2>/dev/null | cut -d= -f2)
    if [ "$st" = saved ] && [ "$t" \> "$START" ]; then
      echo "Saved: $(grep -m1 '^last=' $ROOT/status/$p | cut -d= -f2-)"
      grep -E '^(result|classes|methods|typeinfo|seconds)' $ROOT/status/$p
      return
    fi
    sleep 1
  done
  echo "No result after 2 minutes. Log:"; tail -5 $ROOT/log.txt
}

toggle_game() {
  apps=$(unity_apps)
  set -- $apps "(type a package: edit $CONF)" "Back"
  choose "Unity games found (choose to add/remove)" "$@"
  eval "p=\${$((CHOSEN + 1))}"
  valid_pkg "$p" || return
  if grep -qx "package=$p" $CONF; then
    grep -vx "package=$p" $CONF > $CONF.tmp && mv $CONF.tmp $CONF; echo "Removed $p (takes effect on next game start)"
  else
    echo "package=$p" >> $CONF; echo "Added $p (takes effect on next game start)"
  fi
}

status() {
  echo "Targets: $(targets | tr '\n' ' ')"
  echo "Auto dump: $(get auto_dump)  delay: $(get delay)s  script: $(get script)  typeinfo: $(get typeinfo)"
  echo "strings: $(get strings)  header: $(get header)  metadata: $(get metadata)  lib image: $(get lib_image)"
  echo "Output: $(get out_dir)"
  for p in $(targets); do
    echo "--- $p"; cat $ROOT/status/$p 2>/dev/null | head -12
  done
  echo "--- log"; tail -6 $ROOT/log.txt 2>/dev/null
}

echo "== Il2CppDumper menu =="
status
while true; do
  START=$(date +%Y%m%d_%H%M%S)
  [ "$(get auto_dump)" = 1 ] && AD=ON || AD=OFF
  choose "Menu" "Dump now" "Add/remove game" "Auto dump on start: $AD" "Delay: $(get delay)s" "Status" "Exit"
  case $CHOSEN in
    0) dump_now ;;
    1) toggle_game ;;
    2) [ "$AD" = ON ] && set_key auto_dump 0 || set_key auto_dump 1; echo "Auto dump: $(get auto_dump)" ;;
    3) choose "Delay after start" 5 10 20 30 60 120; set -- 5 10 20 30 60 120; eval "d=\${$((CHOSEN + 1))}"; set_key delay $d; echo "Delay: ${d}s" ;;
    4) status ;;
    *) echo "Bye"; exit 0 ;;
  esac
done
