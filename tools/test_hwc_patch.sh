#!/bin/sh
# Host test of the change to Google's screen service (hook.sh dessert_hwc, tools/patch_hwc_cleanup.py), on a stand-in for the service. With
# Google's as $1 (or in $DESSERT_HWC) the real patch is applied and checked too.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd); H=$ROOT/usb/hook.sh; P=$ROOT/usb/patched/hwc-cleanup.patch
T=$(mktemp -d "${TMPDIR:-/tmp}/hwc.XXXXXX"); trap 'rm -rf "$T"' EXIT
n=0 bad=0
check() { n=$((n + 1)); if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; cat "$T/log" 2>/dev/null; bad=$((bad + 1)); fi; }
hash() { sha256sum "$1" | cut -d' ' -f1; }
S=$T/new/vendor/bin/hw/service
cat > "$T/mount" <<M
#!/bin/sh
[ "\$1" != -t ] || { echo "\$6" > $T/disk; exit 0; }
echo "\$@" > $T/mounted; [ ! -e $T/nomount ] && cp "\$2" "\$3"
M
printf '#!/bin/sh\n[ "$1" = "$(cat %s/disk)" ] && rm -r "$1" %s/disk\n' "$T" "$T" > "$T/umount"; chmod +x "$T/mount" "$T/umount"
eval "$(sed -n '/^dessert_hwc() {/,/^}$/p' "$H")"
log() { echo "$*" >> "$T/log"; }
G=$T/g NEWROOT=$T/new DESSERT_HWC_TMP=$T/tmp DESSERT_MOUNT=$T/mount DESSERT_UMOUNT=$T/umount
mk() {
  rm -rf "$T/g" "$T/new" "$T/tmp" "$T/log" "$T/mounted" "$T/nomount" "$T/disk"; mkdir -p "$T/g/patched" "$T/tmp" "${S%/*}"
  printf abcdefghij > "$S"; printf 'abcd\000%%ghij' > "$T/want"
  printf '# x\norig %s\nnew %s\nat 4 \\000\\045\n' "$(hash "$S")" "$(hash "$T/want")" > "$G/patched/hwc-cleanup.patch"
}
same() { [ "$(cat "$S")" = abcdefghij ] && [ -z "$DESSERT_HWC_RC" ]; }
mk; dessert_hwc "$S"; check "the changed copy takes its place" 'cmp -s "$S" "$T/want"'
check "with the SELinux label of the original" '[ "$DESSERT_HWC_RC" = "    restorecon /vendor/bin/hw/service" ]'
check "from a memory disk of its own, whose folder is gone again" 'grep -q "^--bind $T/tmp/dessert_hwc/service " "$T/mounted" && [ ! -e "$T/disk" ]'
mk; HWC_PATCH=0; dessert_hwc "$S"; check "HWC_PATCH=0: Google's stays" 'same && [ ! -e "$T/mounted" ]'; unset HWC_PATCH
mk; sed -i 's/^orig ./orig x/' "$G/patched/hwc-cleanup.patch"; dessert_hwc "$S"; check "another Google build: Google's stays" 'same && grep -q "NOT patched" "$T/log"'
mk; sed -i 's/^at 4/at 5/' "$G/patched/hwc-cleanup.patch"; dessert_hwc "$S"; check "an unexpected result is not used" 'same && grep -q FAILED "$T/log" && [ -z "$(ls "$T/tmp")" ]'
mk; rm "$G/patched/hwc-cleanup.patch"; dessert_hwc "$S"; check "no patch: Google's stays" same
mk; : > "$T/nomount"; dessert_hwc "$S"; check "the copy cannot take its place: Google's stays" 'same && [ ! -e "$T/disk" ]'
check "called at every start, and the label is set early" 'grep -q "^dessert_hwc .*hwc3-service.drm$" "$H" && sed -n "/^on early-init/,/^$/p" "$H" | grep -q "^.DESSERT_HWC_RC$"'
check "SELinux blocking lets init set that label" 'grep -q "^(allow init hal_graphics_composer_default_exec (file (.*relabelto" "$ROOT/usb/selinux_enforce.cil"'
F=${1:-${DESSERT_HWC:-}}
if [ -n "$F" ]; then
  mk; cp "$F" "$S"; cp "$P" "$G/patched/"; dessert_hwc "$S"; check "Google's own service: the patch applies" '[ "$(hash "$S")" = "$(sed -n "s/^new //p" "$P")" ]'
  mkdir "$T/again"; python3 -I "$ROOT/tools/patch_hwc_cleanup.py" "$F" "$T/again"; check "the patch is what the tool makes" 'cmp -s "$P" "$T/again/hwc-cleanup.patch"'
  check "11 bytes differ" '[ "$(cmp -l "$F" "$S" | wc -l)" -le 11 ]'
else echo "skip Google's service was not given: the real patch is not tried"; fi
echo "$n checks, $bad failed"
[ $bad = 0 ] && echo HWC_PATCH_TEST_PASS
