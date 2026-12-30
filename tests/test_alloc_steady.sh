#!/bin/sh
# Validate schema-6 steady-state benchmark output and harness controls.
set -eu
BENCH="$1"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="$TMP/steady.json"
"$BENCH" --allocator velocity --operations 1000 --frag-blocks 64 --runs 1 \
  --threads 1 --steady-ms 15 --steady-warmup-ms 5 --control-ms 5 \
  --steady-threads 1,2 --json > "$OUT"
python3 - "$OUT" <<'PY'
import json
import math
import sys

with open(sys.argv[1], "r", encoding="utf-8") as f:
    j = json.load(f)
assert j["schema_version"] == 6
assert j["allocator"] == "velocity"
ss = j["steady_state"]
assert ss["enabled"] is True
assert ss["workload_count"] == 9
assert ss["duration_ms"] == 15
assert ss["warmup_ms"] == 5
assert ss["verify_ok"] is True
assert ss["thread_counts"] == [1, 2]
snap = ss["snapshot"]
assert snap is not None
assert snap["live_allocations"] == 0 and snap["bytes_live"] == 0
assert snap["cached_blocks"] == 0 and snap["slabs_current"] == 0
assert snap["mapped_bytes_current"] == 0
expected = [
    "same_thread_mixed",
    "multi_class_mix",
    "sustained_pressure",
    "class_cache_cycle",
    "mpmc_handoff_balanced",
    "remote_free_exchange_sustained",
    "pc_imbalance_producers",
    "pc_imbalance_consumers",
    "thread_churn_sustained",
]
workloads = ss["workloads"]
assert len(workloads) == len(expected) * 2
seen = {}
for entry in workloads:
    assert entry["threads"] in (1, 2)
    assert entry["total_allocator_calls"] > 0
    assert entry["logical_ops"] > 0
    for key in ("allocator_calls_per_sec", "logical_ops_per_sec",
                "ns_per_allocator_call", "scaling_vs_1_thread",
                "scaling_efficiency"):
        assert math.isfinite(entry[key])
    assert entry["scaling_vs_1_thread"] > 0
    seen.setdefault(entry["workload"], set()).add(entry["threads"])
assert list(seen) == expected
for name in expected:
    assert seen[name] == {1, 2}
hc = j["harness_control"]
assert hc["enabled"] is True
assert hc["duration_ms"] == 5
assert hc["control_count"] == 4
assert hc["auto_subtracted"] is False
assert len(hc["controls"]) == 4 * 2
control_names = [
    "same_thread_metadata_only",
    "mpmc_queue_only",
    "exchange_barrier_only",
    "thread_churn_create_join",
]
for c in hc["controls"]:
    assert c["name"] in control_names
    assert c["threads"] in (1, 2)
    assert c["coordination_ops"] > 0
    assert c["coordination_ops_per_sec"] > 0
    assert math.isfinite(c["ns_per_coordination_op"])
assert {c["name"] for c in hc["controls"]} == set(control_names)
# Schema-5 fields remain present and unchanged in shape.
assert len(j["scaling"]) == 1
assert len(j["contention"]) == 6
assert len(j["runs"]) == 1 and j["runs"][0]["verify_ok"] is True
PY
# Default invocation keeps steady controls disabled and preserves short smoke.
OUT2="$TMP/disabled.json"
"$BENCH" --allocator velocity --operations 400 --frag-blocks 32 --runs 1 \
  --threads 1 --json > "$OUT2"
python3 - "$OUT2" <<'PY'
import json
import sys

with open(sys.argv[1], "r", encoding="utf-8") as f:
    j = json.load(f)
assert j["schema_version"] == 6
assert j["steady_state"]["enabled"] is False
assert j["steady_state"]["workloads"] == []
assert j["steady_state"]["snapshot"] is None
assert j["harness_control"]["enabled"] is False
assert j["harness_control"]["controls"] == []
assert len(j["contention"]) == 6
PY
echo "allocator steady-state benchmark test passed"
