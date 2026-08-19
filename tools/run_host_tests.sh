#!/usr/bin/env bash
set -euo pipefail

root_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=$(mktemp -d "${TMPDIR:-/tmp}/openrf-host-tests.XXXXXX")
trap 'rm -rf "$build_dir"' EXIT

cxx=${CXX:-g++}
common=(-std=c++11 -Wall -Wextra -I"$root_dir/test/host" -I"$root_dir/include")

run_test() {
  local name=$1
  shift
  "$cxx" "${common[@]}" "$@" -o "$build_dir/$name"
  "$build_dir/$name"
}

run_test capture_policy_test "$root_dir/test/host/capture_policy_test.cpp"
run_test cc1101_probe_test "$root_dir/test/host/cc1101_probe_test.cpp" "$root_dir/src/cc1101_probe.cpp"
run_test event_dedup_test "$root_dir/test/host/event_dedup_test.cpp" "$root_dir/src/event_dedup.cpp"
run_test home_profile_guard_test "$root_dir/test/host/home_profile_guard_test.cpp"
run_test protocol_decoder_waveform_test "$root_dir/test/host/protocol_decoder_waveform_test.cpp" "$root_dir/src/protocol_decoder.cpp"
run_test rf_policy_test "$root_dir/test/host/rf_policy_test.cpp"
run_test runtime_guard_test "$root_dir/test/host/runtime_guard_test.cpp" "$root_dir/src/runtime_guard.cpp"
run_test scan_policy_test "$root_dir/test/host/scan_policy_test.cpp"
run_test security_state_test "$root_dir/test/host/security_state_test.cpp" "$root_dir/src/security_state.cpp"
run_test two_gig_contract_test "$root_dir/test/host/two_gig_contract_test.cpp"
run_test upload_policy_test "$root_dir/test/host/upload_policy_test.cpp" "$root_dir/src/upload_policy.cpp"
run_test web_auth_test "$root_dir/test/host/web_auth_test.cpp" "$root_dir/src/web_auth.cpp"

echo "host test failures: 0"
