#!/bin/sh
# CLI/config/isolation smoke test for isolated memory evaluation.
set -eu

VELOCITY="$1"
CONF="$2"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="$TMP/out"
mkdir -p "$OUT"

# 1) Explicit config opt-in enables Velocity Memory only for the isolated run.
"$VELOCITY" --config "$CONF" --json memory-eval status > "$OUT/status.out"
grep -q '"effective_velocity_memory": true' "$OUT/status.out"
grep -q '"name": "velocity"' "$OUT/status.out"
grep -q '"config_velocity_memory": true' "$OUT/status.out"
grep -q '"process_allocator_replaced": false' "$OUT/status.out"

# 2) Run Velocity Memory in its own child through config opt-in.
"$VELOCITY" --config "$CONF" --json memory-eval run \
  --eval-allocators velocity --operations 2000 --frag-blocks 128 \
  --runs 1 --threads 1 --timeout 60 > "$OUT/run.out"
grep -q '"ok": true' "$OUT/run.out"
grep -q '"allocator": "velocity"' "$OUT/run.out"
grep -q '"verify_ok": true' "$OUT/run.out"
grep -q '"schema_version": 6' "$OUT/run.out"
grep -q '"scaling"' "$OUT/run.out"
grep -q '"contention"' "$OUT/run.out"
grep -q '"steady_state"' "$OUT/run.out"
grep -q '"harness_control"' "$OUT/run.out"

# 3) CLI override explicitly disables Velocity Memory for this invocation.
set +e
"$VELOCITY" --config "$CONF" --json memory-eval status --no-velocity-memory \
  > "$OUT/disabled.out" 2> "$OUT/disabled.err"
STATUS_RC=$?
"$VELOCITY" --config "$CONF" --json memory-eval run --no-velocity-memory \
  --eval-allocators velocity --operations 2000 --frag-blocks 128 \
  --runs 1 --threads 1 --timeout 60 > /dev/null 2> "$OUT/run-disabled.err"
RUN_RC=$?
set -e
[ "$STATUS_RC" -eq 0 ] || { echo "status --no-velocity-memory failed" >&2; exit 1; }
grep -q '"effective_velocity_memory": false' "$OUT/disabled.out"
grep -q '"status": "disabled"' "$OUT/disabled.out"
[ "$RUN_RC" -ne 0 ] || { echo "disabled velocity run unexpectedly succeeded" >&2; exit 1; }
grep -q 'disabled' "$OUT/run-disabled.err"

# 4) Default status keeps Velocity Memory disabled; normal CLI allocator intact.
"$VELOCITY" --json memory-eval status > "$OUT/default.out"
grep -q '"effective_velocity_memory": false' "$OUT/default.out"
grep -q '"auto_injected": false' "$OUT/default.out"

# 4b) config show reports the evaluation opt-in; invalid --threads is rejected.
"$VELOCITY" --config "$CONF" --json config show > "$OUT/config.out"
grep -q '"velocity_memory_evaluation": true' "$OUT/config.out"
set +e
"$VELOCITY" memory-eval run --eval-allocators glibc --threads 1,99 \
  > /dev/null 2> "$OUT/threads.err"
THREADS_RC=$?
set -e
[ "$THREADS_RC" -eq 2 ] || { echo "invalid --threads did not fail cleanly" >&2; exit 1; }
grep -q 'invalid --threads' "$OUT/threads.err"

# 5) Explicit unknown allocator is rejected without touching parent state.
set +e
"$VELOCITY" memory-eval run --eval-allocators definitely-not-real \
  > /dev/null 2> "$OUT/unknown.err"
UNKNOWN_RC=$?
set -e
[ "$UNKNOWN_RC" -eq 2 ] || { echo "unknown allocator did not fail cleanly" >&2; exit 1; }
grep -q 'unknown allocator' "$OUT/unknown.err"

# 6) Inherited allocator-related environment does not reach evaluation child:
#    run glibc with misleading VELOCITY_BENCH_* set in the parent environment.
VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc \
VELOCITY_BENCH_PRELOAD_LIB=definitely-not-used \
LD_LIBRARY_PATH=/tmp/velocity-eval-should-not-leak \
  "$VELOCITY" --json memory-eval run --eval-allocators glibc \
    --operations 2000 --frag-blocks 128 --runs 1 --threads 1 \
    --timeout 60 > "$OUT/glibc.out"
grep -q '"ok": true' "$OUT/glibc.out"
grep -q '"allocator": "glibc"' "$OUT/glibc.out"

echo "memory-eval CLI test passed"
