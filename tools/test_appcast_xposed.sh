#!/bin/sh
# Host test for the App Cast LSPosed module's pure hook-selection logic (appcast-xposed/). Needs only javac/java, no
# Android and no Xposed: it compiles HookPolicy + PolicyTest and runs the asserts. Finishes in a few seconds.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ -n "${JAVA_HOME:-}" ] && PATH=$JAVA_HOME/bin:$PATH
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
javac -d "$T" \
  "$ROOT/appcast-xposed/src/org/dessert86/appcastbridge/HookPolicy.java" \
  "$ROOT/appcast-xposed/test/org/dessert86/appcastbridge/PolicyTest.java"
java -cp "$T" org.dessert86.appcastbridge.PolicyTest | tee "$T/out"
grep -q APPCAST_XPOSED_POLICY_TEST_PASS "$T/out"
# The module itself, compiled against our placeholders and run with declarations like those on the phone. A placeholder that differs, even only in what
# a function gives back, ends in the NoSuchMethodError it would end in there.
A=$ROOT/appcast-xposed
mkdir "$T/stubs" "$T/module" "$T/runtime"
javac -nowarn -d "$T/stubs" $(find "$A/xposed-api" -name '*.java')
javac -Xlint:-options -cp "$T/stubs" -d "$T/module" $(find "$A/src" -name '*.java')
javac -nowarn -cp "$T/module:$T/stubs" -d "$T/runtime" $(find "$A/test/runtime" -name '*.java')
java -cp "$T/runtime:$T/module:$T/stubs" RunModule | tee "$T/out"
grep -q APPCAST_XPOSED_RUN_TEST_PASS "$T/out"
