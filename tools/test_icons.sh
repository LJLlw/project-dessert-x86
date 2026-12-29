#!/bin/sh
# Host test of the icon packs: icon-tool's parts that need no Android, usb/icons.sh with stand-ins for Android's programs, the init service
# in usb/hook.sh, and that every list of shipped files has the two files. The real thing: tools/qemu_icons_test.py. Prints ICONS_TEST_PASS.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd); U=$ROOT/usb
T=$(mktemp -d "${TMPDIR:-/tmp}/icons.XXXXXX"); trap 'rm -rf "$T"' EXIT
fails=0; ok() { echo "ok   $1"; }; bad() { fails=$((fails + 1)); echo "FAIL $1"; }
is() { [ "$2" = "$3" ] && ok "$1" || bad "$1: got '$2', expected '$3'"; }

mkdir "$T/c"; javac -nowarn -d "$T/c" "$ROOT"/icon-tool/src/org/dessert86/icons/LayerPick.java "$ROOT"/icon-tool/src/org/dessert86/icons/Art.java \
  "$ROOT"/icon-tool/src/org/dessert86/icons/Plan.java "$ROOT"/icon-tool/test/org/dessert86/icons/PlainTest.java && java -cp "$T/c" org.dessert86.icons.PlainTest || fails=$((fails + 1))

SH=bash; command -v busybox >/dev/null && SH="busybox sh"      # the script needs "read -t", which dash has not
B=$T/bin; mkdir -p "$B" "$T/g" "$T/st"; echo jar > "$T/g/icon-tool.jar"; : > "$T/installed"; echo 0 > "$T/render"; echo 0 > "$T/apply"
s() { printf '#!/bin/sh\n%s\n' "$2" > "$B/$1"; chmod +x "$B/$1"; }
s chown 'exit 0'; s sleep 'exec /bin/sleep 0.05'; s setprop "echo \"setprop \$*\" >> $T/calls"
s pm "grep -qx \"\$4\" $T/installed"
s app_process "shift 2; echo \"\$*\" | sed 's#$T##g' >> $T/calls
case \$1 in render) r=\$(head -n 1 $T/render); sed -i 1d $T/render; echo plan > \$4/plan.txt;; apply) r=\$(head -n 1 $T/apply); sed -i 1d $T/apply; [ \"\$r\" = 0 ] && echo state > \$4;; clear) r=0; rm -f \$3;; esac
[ \"\$1\" = render ] || { echo icons=7; echo kept=1; }; [ \"\$r\" = 1 ] && echo 'error=broken pack'; exit \${r:-0}"
ic() { PATH=$B:$PATH DESSERT_ICONS_G=$T/g DESSERT_ICONS_DIR=$T/d DESSERT_ICONS_WORK=$T/w DESSERT_ICONS_WAIT=0 DESSERT_ICONS_QUIET=1 $SH "$U/icons.sh" "$@"; }
go() { : > "$T/calls"; printf '%s\n' $1 > "$T/render"; printf '%s\n' $2 > "$T/apply"; }

is "nothing chosen" "$(ic status 10)" "pack=none"
is "a pack that is not installed" "$(ic set 10 com.pack.a; echo $?)" "this icon pack is not installed
1"
is "no choice kept then" "$(ls "$T/d" | grep -c choice)" 0
echo com.pack.a > "$T/installed"; go 0 0
is "set" "$(ic set 10 com.pack.a | tr '\n' ' ')" "pack=com.pack.a icons=7 kept=1 "
is "render, then apply, then the watcher" "$(cat "$T/calls" | tr '\n' '|')" "render 10 com.pack.a /w|apply 10 /w /d/state.10|setprop ctl.start dessert_icons|"
is "no pictures and no lock left" "$(ls -d "$T/w" "$T/d/lock" 2>/dev/null)" ""
go "0 0" "4 0"; echo old > "$T/d/state.10"
is "an overlay Android lost: everything again" "$(ic sync 10 >/dev/null; echo $?; grep -c render "$T/calls")" "0
2"
go 1 0; echo com.pack.b >> "$T/installed"
is "a pack that cannot be read: the old choice stays" "$(ic set 10 com.pack.b >/dev/null; echo $?; cat "$T/d/choice.10")" "1
com.pack.a"
go 0 0; ic set 10 none > "$T/o"
is "own icons again" "$(cat "$T/o"; cat "$T/calls"; ls "$T/d" | grep -c 'choice\|state')" "pack=none
clear 10 /d/state.10
0"
go 0 0; ic set 10 com.pack.a >/dev/null; : > "$T/installed"; : > "$T/calls"; ic sync 10 >/dev/null
is "pack uninstalled: own icons, choice gone" "$(cat "$T/calls"; ls "$T/d" | grep -c choice)" "clear 10 /d/state.10
0"
is "bad names" "$(ic set 10 '../x'; ic set 1x none; ic nonsense | cut -c1-6)" "bad pack name
bad user
usage:"
is "watch ends when no pack is chosen" "$(ic watch; echo $?)" 0

# watch: before the first unlock it tries again; later only packages.list counts
echo com.pack.a > "$T/installed"; echo com.pack.a > "$T/d/choice.10"; go "3 3 0 0" "0 0"
s inotifyd 'printf "y\t/data/system\tpackages.xml\n"; printf "y\t/data/system\tpackages.list\n"; printf "y\t/data/system\tpackages.list\n"; exec /bin/sleep 2'
ic watch
is "watch: two tries before the unlock, one run, and one for two changes in a row" "$(grep -c render "$T/calls") $(grep -c apply "$T/calls")" "4 2"
mkdir "$T/d/lock"; echo 999999999 > "$T/d/lock/pid"; go 0 0
is "a lock left by a program that is gone" "$(ic sync 10 | head -n 1)" "pack=com.pack.a"
mkdir "$T/d/lock"; echo another-start > "$T/d/lock/boot"; echo $$ > "$T/d/lock/pid"; go 0 0
is "a lock from before a restart, its number taken by another program" "$(ic sync 10 | head -n 1)" "pack=com.pack.a"

sed -n '/^# --- icons service/,/^# --- end icons service ---/p' "$U/hook.sh" > "$T/f.sh"; . "$T/f.sh"; G=$T/none; dessert_icons_rc
is "hook: no files, no service" "$DESSERT_ICONS_RC$DESSERT_ICONS_START" ""
G=$T/g; : > "$G/icons.sh"; dessert_icons_rc
is "hook: one root service with a label, started at boot" "$(echo "$DESSERT_ICONS_RC" | grep -c '^service \|seclabel \|user root\|oneshot\|disabled')$DESSERT_ICONS_START" "5    start dessert_icons"
is "hook: used" "$(grep -c '^\$DESSERT_ICONS_RC$\|^\$DESSERT_ICONS_START$\|^  dessert_icons_rc$' "$U/hook.sh")" 3
for f in tools/deploy_stick.sh tools/install_dualboot.sh tools/make_dessert86_image.sh tools/build_windows.py usb/install.sh; do
  grep -q 'icons\.sh' "$ROOT/$f" && grep -q 'icon-tool\.jar' "$ROOT/$f" && ok "$f ships both" || bad "$f"; done
sh -n "$U/icons.sh" && ok syntax || bad syntax
[ $fails = 0 ] && echo ICONS_TEST_PASS || { echo "$fails failed"; exit 1; }
