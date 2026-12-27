#!/bin/sh
# Processor speed, power mode and temperature: parts of usb/hwdetect.sh, usb/optimize.sh and usb/hook.sh, tried on made-up /sys folders.
# Needs no root and changes nothing on this computer. Run it with sh or "busybox sh"; the last line is POWER_TEST_PASS.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); U=$HERE/../usb
T=$(mktemp -d) || exit 1; trap 'rm -rf "${T:?}"' EXIT
n=0; fails=0; round=0
ok() { n=$((n + 1)); echo "ok   $1"; }
bad() { n=$((n + 1)); fails=$((fails + 1)); echo "FAIL $1"; }
same() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1: expected '$3', got '$2'"; fi; }
fresh() { round=$((round + 1)); mkdir "$T/$1$round"; echo "$T/$1$round"; }   # a new empty folder each time
load() { # SCRIPT PART: takes the lines between the part's two marks, as they are on the stick
  awk -v a="# --- $2 " -v z="# --- end $2 ---" 'index($0, a) == 1 { on = 1 } on; $0 == z { on = 0 }' "$U/$1" > "$T/part.sh"
  grep -q "^# --- end $2" "$T/part.sh" || { echo "FAIL no part '$2' in $1"; exit 1; }
  . "$T/part.sh"
}

# ---------------------------------------------------------------- which modules want a device with a long name
load hwdetect.sh "long modaliases"
MODALIASES_FILE=$T/aliases
cat > "$MODALIASES_FILE" <<'X'
# made up, in the form depmod writes
alias cpu:type:x86,ven*fam*mod*:feature:*01C6* reads_temperature
alias cpu:type:x86,ven0000fam0006mod009A:feature:* knows_alder_lake
alias cpu:type:x86,ven0002fam*mod*:feature:*01C6* only_amd
alias input:b*v*p*e*-e*1,*k*14A,* wants_touch
alias acpi*:LONG000[12]:* one_or_two
alias dmi*:svnMaker*:pnThing*: about_the_pc
alias pci:v00008086d* any_intel
X
features=$(i=0; while [ $i -lt 160 ]; do printf '%04X,' $((i * 2 + 4096)); i=$((i + 1)); done)
wants() { dessert_long_modaliases | tr '\n' ' '; }
alder=cpu:type:x86,ven0000fam0006mod009A:feature:,
same "a feature 800 characters into the name is found" "$(echo "$alder${features}01C6," | wants)" "knows_alder_lake reads_temperature "
same "without it only the model counts" "$(echo "$alder${features}01C7," | wants)" "knows_alder_lake "
same "short names are for modprobe" "$(printf '%s\n' pci:v00008086d00001234sv0sd0bc03sc00i00 acpi:LONG0001: | wants)" ""
same "but not if there is a dot in them" "$(echo acpi:LONG0002:A.B | wants)" "one_or_two "
same "the PC's own name is left out" "$(echo "dmi:bvnA:svnMaker.Inc:pnThing with a long name:and:more:and:more:and:more" | wants)" ""
same "several long names, each module once" "$(printf '%s\n' "$alder${features}01C6," "cpu:type:x86,ven0000fam0006mod0055:feature:,${features}01C6," \
  "input:b0018v04F3p1234e0100-e0,1,3,k14A,ra0,1,2F,35,36,39,mlsfw,and,more" | wants)" "knows_alder_lake reads_temperature wants_touch "
same "nothing in, nothing out" "$(printf '' | wants)" ""
MODALIASES_FILE=$T/none; same "no list of modules" "$(echo "$alder${features}01C6," | wants)" ""
pass=$(sed -n '/^dessert_coldplug_pass() {/,/^}/p' "$U/hwdetect.sh")
case $pass in *'DESSERT_LONG_MODS=$('*dessert_long_modaliases*'modprobe -a -q -b $DESSERT_LONG_MODS'*) ok "hwdetect.sh loads them, except what MODOPTS forbids";; *) bad "hwdetect.sh does not load them";; esac
same "dessert_coldplug always succeeds (the wait for devices comes after it)" "$(sed -n '/^dessert_coldplug() {/,/^}/p' "$U/hwdetect.sh" | tail -n 2 | tr -d '\n ')" "return0}"

# ---------------------------------------------------------------- processor speed
load optimize.sh "cpu power"
KMSG=$T/log
core() { # NUMBER DRIVER GOVERNOR EPP|- GOVERNORS...
  c=$CPUFREQ/policy$1; mkdir "$c"; echo "$2" > "$c/scaling_driver"; echo "$3" > "$c/scaling_governor"
  [ "$4" = - ] || echo "$4" > "$c/energy_performance_preference"
  shift 4; echo "$*" > "$c/scaling_available_governors"
}
# mode, driver, governor and EPP before -> after, the governors the driver offers
while read -r mode driver gov epp _ gov2 epp2 offers; do
  CPUFREQ=$(fresh freq); round=$((round + 1)); core 0 $driver $gov $epp $offers; core 5 $driver $gov $epp $offers
  dessert_cpu_power $mode
  now=$(for c in "$CPUFREQ"/policy*; do echo "$(cat "$c/scaling_governor") $(cat "$c/energy_performance_preference" 2>/dev/null || echo -)"; done | sort -u)
  same "$mode: $driver $gov/$epp" "$now" "$gov2 $epp2"
done <<'X'
balanced    intel_pstate   performance performance         -> powersave   balance_performance performance powersave
balanced    intel_pstate   powersave   performance         -> powersave   balance_performance performance powersave
balanced    intel_pstate   powersave   power               -> powersave   power               performance powersave
balanced    amd-pstate-epp performance performance         -> powersave   balance_performance performance powersave
guard       intel_pstate   performance performance         -> performance performance         performance powersave
guard       intel_pstate   powersave   balance_power       -> powersave   balance_power       performance powersave
performance intel_pstate   powersave   balance_performance -> performance performance         performance powersave
balanced    acpi-cpufreq   performance -                   -> schedutil   -                   ondemand powersave performance schedutil
balanced    intel_cpufreq  powersave   -                   -> schedutil   -                   schedutil powersave performance
balanced    acpi-cpufreq   performance -                   -> ondemand    -                   powersave ondemand performance
balanced    acpi-cpufreq   performance -                   -> performance -                   powersave performance
balanced    amd-pstate     conservative -                  -> conservative -                  conservative schedutil
guard       acpi-cpufreq   powersave   -                   -> schedutil   -                   powersave performance schedutil
guard       acpi-cpufreq   performance -                   -> performance -                   powersave performance schedutil
performance acpi-cpufreq   schedutil   -                   -> performance -                   powersave performance schedutil
X
CPUFREQ=$(fresh mixed); for c in 0 1 2; do core $c intel_pstate performance performance; done; core 3 intel_pstate powersave power
dessert_cpu_power balanced; same "one line in the kernel log, equal cores counted together" "$(cat "$KMSG")" \
  "dessert-cpu: balanced; 3 x intel_pstate powersave balance_performance; 1 x intel_pstate powersave power"
CPUFREQ=$T/nothing; dessert_cpu_power guard; same "a computer without cpufreq" "$(cat "$KMSG")" "dessert-cpu: guard; no cpufreq"

# ---------------------------------------------------------------- power mode (platform profile)
load optimize.sh "cpu limits"   # (dessert_power_mode calls it)
load optimize.sh "power mode"
PROPS=$T/props; : > "$PROPS"
getprop() { sed -n "s/^$1=//p" "$PROPS" | tail -n 1; }
setprop() { echo "$1=$2" >> "$PROPS"; }
KMSG=$T/pmk; export KMSG
pp_tree() { # dell choices
  rm -rf "$T/pp"; mkdir -p "$T/pp/class/platform-profile/platform-profile-0" "$T/pp/class/platform-profile/platform-profile-1" "$T/pp/firmware/acpi" "$T/ppcpu/policy0" "$T/ppcpu/policy1"
  d=$T/pp/class/platform-profile/platform-profile-0; echo "SoC Power Slider" > "$d/name"; echo "low-power balanced performance" > "$d/choices"; echo balanced > "$d/profile"
  d=$T/pp/class/platform-profile/platform-profile-1; echo dell-pc > "$d/name"; echo "${1:-balanced cool quiet performance}" > "$d/choices"; echo "${2:-balanced}" > "$d/profile"
  for c in 0 1; do echo balance_performance > "$T/ppcpu/policy$c/energy_performance_preference"; done
  : > "$PROPS"; : > "$KMSG"
}
DP=$T/pp/class/platform-profile/platform-profile-1
PPSYS=$T/pp; CPUFREQ=$T/ppcpu
prof() { cat "$DP/profile"; }
epp() { cat "$T/ppcpu/policy1/energy_performance_preference"; }
pp_tree
dessert_power_mode quiet; [ "$(prof)" = quiet ] && [ "$(epp)" = balance_power ] && [ "$(cat "$T/pp/class/platform-profile/platform-profile-0/profile")" = balanced ] \
  && ok "power mode quiet: dell-pc set (not the SoC slider), EPP balance_power" || bad "power mode quiet ($(prof), $(epp))"
grep -q '^dessert-power: quiet: dell-pc balanced -> quiet, EPP balance_power (choices: balanced cool quiet performance)$' "$KMSG" && ok "power mode: one kernel log line" || bad "power mode log: $(cat "$KMSG")"
dessert_power_mode performance; [ "$(prof)" = performance ] && [ "$(epp)" = performance ] && ok "power mode performance" || bad "power mode performance"
dessert_power_mode balanced; [ "$(prof)" = balanced ] && [ "$(epp)" = balance_performance ] && ok "power mode balanced" || bad "power mode balanced"
pp_tree "balanced low-power performance"; dessert_power_mode cool; [ "$(prof)" = low-power ] && ok "power mode cool falls back to low-power" || bad "cool fallback ($(prof))"
pp_tree "balanced performance"; dessert_power_mode quiet; [ "$(prof)" = balanced ] && ok "power mode quiet without quiet/cool: balanced" || bad "quiet fallback ($(prof))"
pp_tree "low-power performance" performance; dessert_power_mode balanced; [ "$(prof)" = performance ] && grep -q "none of 'balanced' in 'low-power performance', performance kept" "$KMSG" \
  && ok "a mode the laptop lacks entirely: profile kept, logged" || bad "missing mode: $(cat "$KMSG")"
pp_tree; echo performance > "$DP/profile"; echo 'ro.dessert.cpu_performance=1' > "$PROPS"; dessert_power_mode quiet; [ "$(epp)" = balance_performance ] && [ "$(prof)" = quiet ] \
  && ok "CPU_PERFORMANCE=1: EPP left alone" || bad "CPU_PERFORMANCE EPP ($(epp))"
pp_tree; dessert_power_mode off; [ "$(prof)" = balanced ] && [ ! -s "$KMSG" ] && ok "power mode off: nothing" || bad "power mode off"
# auto: Battery Saver only
pp_tree "balanced cool quiet performance" performance
SLIDER="balanced 1 4" dessert_power_mode auto; [ "$(prof)" = performance ] && [ "$(epp)" = balance_performance ] && [ ! -s "$KMSG" ] && ok "auto, default slider: the laptop's profile and EPP stay, nothing logged" || bad "auto default"
SLIDER=performance dessert_power_mode auto; [ "$(prof)" = performance ] && [ ! -s "$KMSG" ] && ok "auto, launch boost: ignored, nothing logged" || bad "auto boost"
SLIDER="balanced 4 2" dessert_power_mode auto; [ "$(prof)" = quiet ] && [ "$(epp)" = balance_power ] && [ "$(getprop persist.sys.dessert.pp_normal)" = performance ] \
  && ok "auto, Battery Saver (balanced 4 2): quiet, the previous profile saved" || bad "auto saver ($(prof))"
: > "$KMSG"; SLIDER="balanced 4 2" dessert_power_mode auto; [ ! -s "$KMSG" ] && ok "auto, Battery Saver again: already done, nothing logged" || bad "auto saver repeat"
SLIDER=performance dessert_power_mode auto; [ "$(prof)" = quiet ] && ok "auto, boost during Battery Saver: stays quiet" || bad "auto boost in saver"
SLIDER="balanced 1 4" dessert_power_mode auto; [ "$(prof)" = performance ] && [ "$(epp)" = performance ] && [ "$(getprop persist.sys.dessert.pp_low)" = 0 ] \
  && ok "auto, Battery Saver off: back to the saved profile" || bad "auto restore ($(prof))"
# shut down during Battery Saver: the firmware keeps quiet; the next boot (default slider) restores
SLIDER="low-power" dessert_power_mode auto; [ "$(prof)" = quiet ] || bad "auto low-power"
sed -i '/^vendor/d' "$PROPS"   # a restart: persist.* stay, the profile stays quiet in the firmware
SLIDER="balanced 1 4" dessert_power_mode auto; [ "$(prof)" = performance ] && ok "auto after a shutdown in Battery Saver: profile restored at the next boot" || bad "auto after restart ($(prof))"
# a user change while not in Battery Saver is respected next time
echo cool > "$DP/profile"; SLIDER="balanced 4 2" dessert_power_mode auto; SLIDER="balanced 1 4" dessert_power_mode auto
[ "$(prof)" = cool ] && ok "auto: a profile changed outside Battery Saver is the one restored" || bad "auto user change ($(prof))"
# legacy file only, and no profile at all
rm -rf "$T/pp/class"; echo "quiet balanced performance" > "$T/pp/firmware/acpi/platform_profile_choices"; echo balanced > "$T/pp/firmware/acpi/platform_profile"
dessert_power_mode quiet; [ "$(cat "$T/pp/firmware/acpi/platform_profile")" = quiet ] && ok "legacy /sys/firmware/acpi/platform_profile" || bad "legacy platform_profile"
rm -rf "$T/pp/firmware"; : > "$KMSG"; dessert_power_mode quiet; grep -q 'no platform profile on this laptop' "$KMSG" && ok "no platform profile: logged, nothing else" || bad "no platform profile"
# The profile is a firmware call on Dell (18 s freezes, Latitude 7400): count every access over a series of Android's slider moves.
sed -n 's/^dessert_pp_\([gs]et\)() {/real_dessert_pp_\1() {/p' "$U/optimize.sh" > "$T/real.sh"; . "$T/real.sh"
dessert_pp_get() { echo get >> "$T/acc"; real_dessert_pp_get "$@"; }
dessert_pp_set() { echo set >> "$T/acc"; real_dessert_pp_set "$@"; }
moves() { # POWER_MODE: 50 app launches (boost, back to normal), as init starts optimize.sh mode
  echo "ro.dessert.power_mode=$1" >> "$PROPS"; i=0
  while [ $i -lt 50 ]; do for v in performance "balanced 1 4"; do echo "vendor.powerhal.socslider=$v" >> "$PROPS"; dessert_power_mode; done; i=$((i+1)); done
}
unset SLIDER
for m in quiet cool balanced performance auto off; do
  pp_tree; : > "$T/acc"; echo vendor.powertool.init=1 >> "$PROPS"; moves $m
  case $m in quiet|cool|performance) w=1;; *) w=0;; esac
  n_s=$(grep -c set "$T/acc"); n_g=$(grep -c get "$T/acc")
  [ "$n_s" = $w ] && [ "$n_g" -le 2 ] && [ "$(wc -l < "$KMSG")" -le 1 ] && ok "POWER_MODE=$m, 100 slider moves: profile written $n_s times, read $n_g" || bad "POWER_MODE=$m: $n_s writes, $n_g reads, $(wc -l < "$KMSG") log lines"
done
pp_tree; : > "$T/acc"; echo ro.dessert.power_mode=quiet >> "$PROPS"; dessert_power_mode; echo balanced > "$DP/profile"; echo vendor.powertool.init=1 >> "$PROPS"; dessert_power_mode
[ "$(prof)" = quiet ] && ok "set before powertool's boot default overwrote it: applied again after it" || bad "boot order ($(prof))"
pp_tree "balanced cool quiet performance" performance; : > "$T/acc"; printf '%s\n' vendor.powertool.init=1 "vendor.powerhal.socslider=balanced 4 2" >> "$PROPS"; i=0
while [ $i -lt 20 ]; do dessert_power_mode; i=$((i+1)); done
[ "$(prof)" = quiet ] && [ "$(grep -c set "$T/acc")" = 1 ] && [ "$(grep -c get "$T/acc")" = 2 ] && ok "auto, Battery Saver: applied once, then left alone" || bad "auto saver accesses: $(tr '\n' ' ' < "$T/acc")"
echo "vendor.powerhal.socslider=balanced 1 4" >> "$PROPS"; dessert_power_mode; [ "$(prof)" = performance ] || bad "auto saver off ($(prof))"
echo "vendor.powerhal.socslider=balanced 4 2" >> "$PROPS"; dessert_power_mode; [ "$(prof)" = quiet ] && ok "auto, Battery Saver off and on again: follows" || bad "auto saver again ($(prof))"
# powertool only for Intel's slider
POWERTOOL=$T/powertool; printf '#!/bin/sh\nprintf "%%s|" "$@" >> "%s"\n' "$T/pt" > "$POWERTOOL"; chmod +x "$POWERTOOL"; export POWERTOOL
pp_tree; : > "$T/pt"; dessert_soc_slider "balanced 1 4"; [ "$(cat "$T/pt")" = "set-soc-slider|balanced 1 4|" ] && ok "Intel's slider first: powertool runs with the same argument" || bad "slider present: '$(cat "$T/pt")'"
echo dell-pc > "$T/pp/class/platform-profile/platform-profile-0/name"; : > "$T/pt"; dessert_soc_slider performance; dessert_soc_slider "balanced 1 4"
[ ! -s "$T/pt" ] && [ "$(grep -c "powertool kept off" "$KMSG")" = 1 ] && ok "the laptop's own profile first: powertool not run, logged once" || bad "dell-pc first: '$(cat "$T/pt")' / $(cat "$KMSG")"
rm -rf "$T/pp/class"; : > "$T/pt"; dessert_soc_slider performance; [ ! -s "$T/pt" ] && ok "no platform profile: powertool not run" || bad "no profile: powertool ran"
unset -f getprop setprop; unset PPSYS CPUFREQ KMSG POWERTOOL
# Google's powertool.rc, the lines as in the image (Google build 17068098)
sed -n '/^dessert_powertool_rc() {/,/^}/p' "$U/hook.sh" > "$T/part.sh"; . "$T/part.sh"
cat > "$T/pt.rc" <<'EOF'
on property:sys.boot_completed=1
    exec - root system -- /vendor/bin/powertool set-default-power-preference
    setprop vendor.powertool.init 1

on property:vendor.powerhal.epp=*
    exec_background - root system -- /vendor/bin/powertool set-epp ${vendor.powerhal.epp}

on property:vendor.powerhal.socslider=*
    exec_background - root system -- /vendor/bin/powertool set-soc-slider ${vendor.powerhal.socslider}
EOF
dessert_powertool_rc "$T/pt.rc" "$T/pt.out" && [ "$(grep -vxF -f "$T/pt.rc" "$T/pt.out" | wc -l)" = 1 ] && [ "$(wc -l < "$T/pt.rc")" = "$(wc -l < "$T/pt.out")" ] \
  && grep -qxF '    exec_background u:r:shell:s0 root root -- /system/bin/sh /postinstall/dessert/optimize.sh slider ${vendor.powerhal.socslider}' "$T/pt.out" \
  && ok "powertool.rc: only the slider action goes through optimize.sh" || bad "powertool.rc: $(diff "$T/pt.rc" "$T/pt.out")"
echo 'on boot' > "$T/pt2.rc"; ! dessert_powertool_rc "$T/pt2.rc" "$T/pt.out" && ok "another powertool.rc without that action: kept" || bad "unknown powertool.rc accepted"
grep -q '^service dessert_powermode /system/bin/sh /postinstall/dessert/optimize.sh mode$' "$U/hook.sh" && grep -q '^on property:vendor.powerhal.socslider=\*$' "$U/hook.sh" \
  && grep -q '^on property:vendor.powertool.init=1$' "$U/hook.sh" && grep -q 'echo "ro.dessert.power_mode=' "$U/hook.sh" && ok "dessert.rc: dessert_powermode after powertool and on each slider move" || bad "power mode wiring"

# ---------------------------------------------------------------- temperature for Google's thermal service
load hook.sh "thermal HAL config"
zones() { round=$((round + 1)); THERMAL=$(fresh zones); z=0; for type in "$@"; do mkdir "$THERMAL/thermal_zone$z"; echo "$type" > "$THERMAL/thermal_zone$z/type"; z=$((z + 1)); done; }
for has in "" "acpitz" "acpitz x86_pkg_temperature iwlwifi_1"; do
  zones $has; if out=$(dessert_thermal_config); then bad "sensors '$has': says there is a file"; else same "sensors '$has': no file" "$out" ""; fi
done
zones acpitz iwlwifi_1 x86_pkg_temp
if dessert_thermal_config > "$T/thermal.json"; then ok "the processor's sensor: a file"; else bad "the processor's sensor: no file"; fi
if command -v python3 > /dev/null; then
  cat > "$T/show.py" <<'X'
import json, sys
sensors = json.load(open(sys.argv[1]))['Sensors']
print(len(sensors), *[sensors[0][k] for k in ('Name', 'Type', 'Multiplier', 'Monitor')], *sensors[0]['HotThreshold'])
X
  same "it names that sensor, without any limit" "$(python3 -I "$T/show.py" "$T/thermal.json" 2>&1)" "1 x86_pkg_temp CPU 0.001 False NAN NAN NAN NAN NAN NAN NAN"
fi

# ---------------------------------------------------------------- do the scripts use it
has() { if grep -qE -e "$3" "$2"; then ok "$1"; else bad "$1"; fi; }
if grep -qE 'cpu[0-9]+/cpufreq/scaling_governor performance' "$U/hook.sh"; then bad "full speed is set again when Android has started"; else ok "full speed is not set again when Android has started"; fi
has "it is ended instead, by a command with its SELinux label" "$U/hook.sh" 'CPURC="exec u:r:shell:s0 root root -- /system/bin/sh /postinstall/dessert/optimize\.sh cpu balanced"'
has "that command is in the start script" "$U/hook.sh" '^ +\$CPURC$'
has "hook.sh says when full speed is wanted" "$U/hook.sh" 'ro\.dessert\.cpu_performance=1'
has "optimize.sh asks for it" "$U/optimize.sh" 'getprop ro\.dessert\.cpu_performance'
has "power.txt: started" "$U/hook.sh" '^ +start dessert_powerdiag$'
diag=$(sed -n 's/boot-\$N//; /^service dessert_powerdiag /p' "$U/hook.sh")
case $diag in '') bad "power.txt: no service";; *'$'*|*'`'*|*'\'*) bad "power.txt: its line has something Android's init would replace";; *) ok "power.txt: nothing in its line for Android's init to replace";; esac
for s in "$U/install.sh" "$HERE/deploy_stick.sh" "$HERE/make_dessert86_image.sh" "$HERE/install_dualboot.sh"; do has "${s##*/} copies optimize.sh" "$s" '^(FILES=|for f in ).*optimize\.sh'; done

echo "$n checks, $fails failed"
[ "$fails" = 0 ] || exit 1
echo POWER_TEST_PASS
