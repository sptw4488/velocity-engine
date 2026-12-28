#!/bin/sh
set -eu
if [ -z "${VELOCITY_TEST_LIB:-}" ]; then
  echo "VELOCITY_TEST_LIB not set" >&2
  exit 2
fi
# Verify the shared library exports the C ABI symbols.
for sym in velocity_runtime_init velocity_runtime_destroy velocity_runtime_version; do
  if ! nm -D --defined-only "$VELOCITY_TEST_LIB" | awk '{print $NF}' | grep -qx "$sym"; then
    echo "missing exported symbol: $sym" >&2
    exit 1
  fi
done
echo "runtime ABI symbols present"
