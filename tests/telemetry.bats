#!/usr/bin/env bats

setup() {
  ROOT="$BATS_TEST_DIRNAME/.."
  export HOME="$BATS_TEST_TMPDIR/home"
  export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share"
  export HELPER_TELEMETRY=0
  mkdir -p "$HOME"
}

@test "telemetry privacy and delivery unit tests" {
  run python3 -m unittest discover -s "$ROOT/tests" -p test_telemetry.py
  echo "$output"
  [ "$status" -eq 0 ]
}

@test "telemetry status is disabled and never prints credentials" {
  export HELPER_BETTER_STACK_TOKEN=secret-token-value
  run "$ROOT/3dmark-helper.sh" telemetry status
  [ "$status" -eq 0 ]
  [[ $output == *'"enabled": false'* ]]
  [[ $output != *secret-token-value* ]]
}

@test "fresh install has configured default telemetry without an SDK" {
  unset HELPER_TELEMETRY HELPER_BETTER_STACK_DSN HELPER_BETTER_STACK_ENDPOINT HELPER_BETTER_STACK_TOKEN
  run "$ROOT/3dmark-helper.sh" telemetry status
  [ "$status" -eq 0 ]
  [[ $output == *'"enabled": true'* ]]
  [[ $output == *'"logs_configured": true'* ]]
  [[ $output == *'"errors_configured": true'* ]]
  [[ $output == *'"transport": "stdlib-http"'* ]]
}

@test "disabled connection test explains how to re-enable reporting" {
  run "$ROOT/3dmark-helper.sh" telemetry test
  [ "$status" -eq 1 ]
  [[ $output == *disabled* ]]
}

@test "reporter failure preserves command exit and ignores key arguments" {
  export HELPER_TELEMETRY=1 REPORT="$BATS_TEST_TMPDIR/report"
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_python() { printf "%s\n" "$@" >"$REPORT"; return 42; }; telemetry_start key PRIVATE-CD-KEY; exit 7' _ "$ROOT"
  [ "$status" -eq 7 ]
  ! grep -q PRIVATE-CD-KEY "$REPORT"
  grep -qx 7 "$REPORT"
}

@test "unhandled failure keeps its status and source line" {
  export HELPER_TELEMETRY=1 REPORT="$BATS_TEST_TMPDIR/report"
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_python() { printf "%s\n" "$@" >"$REPORT"; }; telemetry_start prefix 3dmark; false; echo unreachable' _ "$ROOT"
  [ "$status" -eq 1 ]
  [[ $output != *unreachable* ]]
  [ "$(tail -1 "$REPORT")" -gt 0 ]
}

@test "termination is recorded as cancellation with original signal status" {
  export HELPER_TELEMETRY=1 REPORT="$BATS_TEST_TMPDIR/report"
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_python() { printf "%s\n" "$@" >"$REPORT"; }; telemetry_start install; kill -TERM $$' _ "$ROOT"
  [ "$status" -eq 143 ]
  grep -qx 143 "$REPORT"
}

@test "operating system version cannot overwrite the telemetry release" {
  export HELPER_TELEMETRY=1 REPORT="$BATS_TEST_TMPDIR/report"
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_python() { printf "%s\n" "$@" >"$REPORT"; }; telemetry_start doctor; VERSION="26.10 (Example)"; exit 0' _ "$ROOT"
  [ "$status" -eq 0 ]
  grep -qx "$(cat "$ROOT/VERSION")" "$REPORT"
  ! grep -q Example "$REPORT"
}

@test "explicit fatal errors record a source line without sending the message" {
  export HELPER_TELEMETRY=1 REPORT="$BATS_TEST_TMPDIR/report"
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_python() { printf "%s\n" "$@" >"$REPORT"; }; telemetry_start setup; die PRIVATE-ERROR-TEXT' _ "$ROOT"
  [ "$status" -eq 1 ]
  [ "$(tail -1 "$REPORT")" -gt 0 ]
  ! grep -q PRIVATE-ERROR-TEXT "$REPORT"
}

@test "successful command remains successful with broken telemetry configuration" {
  export HELPER_TELEMETRY=1 HELPER_BETTER_STACK_DSN=https://invalid.example/1
  run bash -c 'source "$1/3dmark-helper.sh"; telemetry_start doctor; exit 0' _ "$ROOT"
  [ "$status" -eq 0 ]
}
