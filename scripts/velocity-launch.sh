#!/bin/sh
# Per-process launch wrapper for Velocity Engine.
# Diagnostics-only by default. Instrumentation is opt-in per launch and
# never modifies system files, Proton prefixes, or game installations.
set -eu

script_dir="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
project_root="$(CDPATH= cd -- "$script_dir/.." && pwd)"

enable_vulkan=0
enable_opengl=0
out_dir=""
print_env=0
usage() {
  echo "usage: velocity-launch [--vulkan] [--opengl] [--out-dir DIR] [--print-env] -- <command> [args...]" >&2
  echo "  (set VELOCITY_ROOT=/path/to/build-or-prefix to point at build artifacts)" >&2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --vulkan) enable_vulkan=1; shift ;;
    --opengl) enable_opengl=1; shift ;;
    --out-dir)
      [ $# -ge 2 ] || { usage; exit 2; }
      out_dir="$2"; shift 2 ;;
    --print-env) print_env=1; shift ;;
    --help|-h) usage; exit 0 ;;
    --) shift; break ;;
    *) break ;;
  esac
done

if [ $# -lt 1 ]; then
  usage
  exit 2
fi

# Locate installed or build-tree artifacts.
lib_dir=""
layer_dir=""
if [ -n "${VELOCITY_ROOT:-}" ]; then
  if [ -f "$VELOCITY_ROOT/libvelocity.so" ]; then
    lib_dir="$VELOCITY_ROOT"
  elif [ -f "$VELOCITY_ROOT/lib/libvelocity.so" ]; then
    lib_dir="$VELOCITY_ROOT/lib"
  fi
  if [ -d "$VELOCITY_ROOT/layer" ]; then
    layer_dir="$VELOCITY_ROOT/layer"
  elif [ -d "$VELOCITY_ROOT/share/vulkan/explicit_layer.d" ]; then
    layer_dir="$VELOCITY_ROOT/share/vulkan/explicit_layer.d"
  fi
fi
if [ -z "$lib_dir" ]; then
  if [ -f "$project_root/build/libvelocity.so" ]; then
    lib_dir="$project_root/build"
  elif [ -f "$project_root/lib/libvelocity.so" ]; then
    lib_dir="$project_root/lib"
  elif [ -f "$project_root/../lib/libvelocity.so" ]; then
    lib_dir="$project_root/../lib"
  fi
fi
if [ -z "$layer_dir" ]; then
  if [ -f "$project_root/build/layer/VkLayer_velocity.json" ]; then
    layer_dir="$project_root/build/layer"
  elif [ -f "$project_root/share/vulkan/explicit_layer.d/VkLayer_velocity.json" ]; then
    layer_dir="$project_root/share/vulkan/explicit_layer.d"
  elif [ -f "$project_root/../share/vulkan/explicit_layer.d/VkLayer_velocity.json" ]; then
    layer_dir="$project_root/../share/vulkan/explicit_layer.d"
  fi
fi

if [ -z "$out_dir" ]; then
  state_home="${XDG_STATE_HOME:-$HOME/.local/state}"
  out_dir="$state_home/velocity-engine/runs/$(date +%Y%m%d-%H%M%S)-$$"
fi

set -- "$@" # keep command args
if [ "$print_env" -eq 1 ]; then
  echo "VELOCITY_RUN_OUT=$out_dir"
  [ "$enable_vulkan" -eq 1 ] && echo "vulkan layer: VK_LAYER_VELOCITY_diagnostics ($layer_dir)"
  [ "$enable_opengl" -eq 1 ] && echo "opengl preload: $lib_dir/libvelocity.so"
  exit 0
fi

mkdir -p "$out_dir"

if [ "$enable_vulkan" -eq 1 ]; then
  if [ -z "$layer_dir" ] || [ ! -f "$layer_dir/VkLayer_velocity.json" ]; then
    echo "velocity-launch: Vulkan layer manifest not found" >&2
    exit 1
  fi
  export VK_LAYER_PATH="${VK_LAYER_PATH:+$VK_LAYER_PATH:}$layer_dir"
  export VK_INSTANCE_LAYERS="${VK_INSTANCE_LAYERS:+$VK_INSTANCE_LAYERS:}VK_LAYER_VELOCITY_diagnostics"
  export VELOCITY_VK_OUTPUT="$out_dir/vulkan.json"
fi
if [ "$enable_opengl" -eq 1 ]; then
  if [ -z "$lib_dir" ] || [ ! -f "$lib_dir/libvelocity.so" ]; then
    echo "velocity-launch: libvelocity.so not found" >&2
    exit 1
  fi
  export LD_PRELOAD="$lib_dir/libvelocity.so${LD_PRELOAD:+:$LD_PRELOAD}"
  export VELOCITY_GL_INSTRUMENT=1
  export VELOCITY_GL_OUTPUT="$out_dir/opengl.json"
fi

exec "$@"
