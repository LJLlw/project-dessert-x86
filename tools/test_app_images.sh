#!/bin/sh
# Test of optimize.sh's "damaged app images" step with stand-ins for Android's commands: only an app that crashed three times while ART
# loaded its compiled image loses that image.       sh tools/test_app_images.sh        Prints APP_IMAGES_TEST_PASS.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/appimg.XXXXXX"); trap 'rm -rf "$T"' EXIT
sed -n '/^# --- damaged app images/,/^# --- end damaged app images ---/p' "$HERE/../usb/optimize.sh" > "$T/block.sh"
[ -s "$T/block.sh" ] || { echo "FAIL block not found in usb/optimize.sh"; exit 1; }
. "$T/block.sh"
fails=0; KMSG=$T/kmsg
ck() { [ "$2" = "$3" ] && echo "ok   $1" || { fails=$((fails+1)); echo "FAIL $1: wanted '$3', got '$2'"; }; }
P='12-25 20:19:03.032 10151 10151 F DEBUG   :'
crash() { # PROCESS FUNCTION: one crash as in report 89df4209
  echo "$P Cmdline: $1"; echo "$P pid: 1, ppid: 2, tid: 1, name: x  >>> $1 <<<"
  echo "$P       #00 pc 00000000007279b8  /apex/com.android.art/lib64/libart.so (void art::mirror::Object::VisitReferences<false>)"
  echo "$P       #02 pc 0000000000720112  /apex/com.android.art/lib64/libart.so (art::gc::space::$2(char const*, art::OatFile const*))"
}
logcat() { cat "$T/crash"; }
cmd() { echo "$*" >> "$T/cmd"; echo Success; }
I=ImageSpace::CreateFromAppImage
run() { rm -f "$T/cmd"; dessert_app_images; cat "$T/cmd" 2>/dev/null; }
{ crash android.process.acore $I; crash android.process.acore $I; } > "$T/crash"
ck "two crashes: nothing yet" "$(run)" ""
{ crash com.a.b Other::Thing; crash com.a.b Other::Thing; crash com.a.b Other::Thing; crash com.a.b Other::Thing; } >> "$T/crash"
ck "other crashes do not count" "$(run)" ""
{ crash android.process.acore $I; crash com.x.y:remote $I; crash com.x.y $I; crash com.x.y $I; } >> "$T/crash"
ck "three: Contacts storage by its packages, another app by its name" "$(run)" "package compile --reset com.android.providers.contacts
package compile --reset com.android.providers.userdictionary
package compile --reset com.x.y"
dessert_app_images; rm -f "$T/cmd"; dessert_app_images
ck "the same crashes do not count twice" "$(cat "$T/cmd" 2>/dev/null)" ""
[ $fails = 0 ] && echo APP_IMAGES_TEST_PASS || { echo "APP_IMAGES_TEST_FAIL ($fails)"; exit 1; }
