# Runs at install (Magisk, KernelSU, APatch).
ROOT=/data/adb/il2cppdumper
mkdir -p $ROOT/trigger $ROOT/status
if [ ! -f $ROOT/config.conf ]; then
  cat > $ROOT/config.conf <<'CONF'
package=com.dts.freefiremax
auto_dump=1
delay=20
script=1
typeinfo=1
strings=1
header=1
metadata=1
lib_image=1
unity_version=1
wait_lib=60
lib=libil2cpp.so
out_dir=/storage/emulated/0/Download/dumps-zygisk
CONF
  ui_print "- New config: $ROOT/config.conf (target: com.dts.freefiremax)"
else
  ui_print "- Keeping config: $ROOT/config.conf"
fi
set_perm_recursive $MODPATH 0 0 0755 0644
set_perm $MODPATH/action.sh 0 0 0755
ui_print "- Menu: KernelSU / APatch / MMRL -> module WebUI"
ui_print "        Magisk -> Action button (volume keys)"
ui_print "- Dumps: Download/dumps-zygisk/<package>/"
ui_print "- Reboot, then open the game."
