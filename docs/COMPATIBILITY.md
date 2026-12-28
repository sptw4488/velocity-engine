# Compatibility and Observability Matrix

Velocity Engine is observational by default. It never patches or replaces Proton,
Wine, DXVK, or VKD3D-Proton, and never forces swapchain settings.

## Activation
- Vulkan layer: opt-in per process via `VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics`
  with `VK_LAYER_PATH` pointing at the manifest. The manifest supports
  `VELOCITY_VK_LAYER_DISABLE=1` to disable the layer.
- OpenGL preload: opt-in per process via `LD_PRELOAD=libvelocity.so` and
  `VELOCITY_GL_INSTRUMENT=1`. Output is written only when `VELOCITY_GL_OUTPUT` is set.
- Launcher: `velocity-launch --vulkan --opengl -- <command>` sets these variables for
  the child process only.

## Native Linux (Vulkan / OpenGL)
| Metric | Observable? | Source |
|---|---|---|
| Frame/present intervals (CPU present/swap timestamps) | Yes | Vulkan `vkQueuePresentKHR`, GLX/EGL swap hooks |
| CPU submission call count and batch count | Yes | Vulkan `vkQueueSubmit` |
| Fence wait CPU duration | Yes (CPU wait time) | Vulkan `vkWaitForFences` wrapper |
| Queue/device idle wait CPU duration | Yes | `vkQueueWaitIdle`, `vkDeviceWaitIdle` |
| Swapchain/acquire/fence/semaphore/pipeline counts | Yes | Vulkan object calls |
| GPU execution time per frame | No (not claimed) | Requires timestamp queries added by app/tool |
| Displayed-frame / presentation-to-display timing | No | Requires compositor/display instrumentation |
| Input-to-photon latency | No | Requires hardware/external measurement |
| GPU utilization/frequency/VRAM | Only if driver exposes sysfs/NVML | `velocity gpu` |

## Steam (native games)
- Steam itself does not block per-process env activation. Use the launcher in the
  game's launch options:
  `velocity-launch --vulkan --opengl -- %command%`
- The layer/preload only affects that game process.

## Proton / Wine / DXVK / VKD3D-Proton
- DXVK and VKD3D-Proton translate Direct3D to Vulkan. When the Vulkan layer is
  enabled for the game process, Velocity observes the resulting Vulkan calls
  (queue submit, present, acquire, fences/semaphores, pipelines). It does **not**
  observe Direct3D calls before translation, shader compilation time inside DXVK,
  or Wine internal synchronization directly.
- OpenGL preload hooks only interpose GLX/EGL symbols in the process that loads
  them; they do not modify Wine's DLLs or Proton's files.
- `velocity-launch --vulkan --opengl -- <proton command>` preserves
  `STEAM_COMPAT_DATA_PATH` and all Proton environment variables.
- Proton compatibility is validated by keeping the layer purely observational:
  no swapchain settings are changed, no device features/extensions are added, and
  no Vulkan calls are reordered or synthesized.
- `velocity doctor` reports whether Steam/Proton environment variables are present
  in the current process (`steam.session`, `proton.env`).

## Known limitations
- The Vulkan layer validates loader negotiation and chaining on the tested system
  (loader 1.4.370, Intel ANV). AMD/NVIDIA Vulkan hardware validation is not
  available on the test host and is not claimed.
- Per-frame GPU execution time and displayed-frame timing are not observed and are
  never reported as available.
- `vkQueuePresentKHR` timestamps measure when the CPU submits the present, not
  when the image is displayed.
- Fence wait durations include scheduler delays while the CPU thread is blocked.


## Phase 11 real validation results (host)
- Real GLX (`glx_smoke`) and EGL (`egl_smoke`) apps on Mesa Intel driver under
  `LD_PRELOAD=libvelocity.so`: 30/30 swaps captured, intervals recorded.
- Real Vulkan loader + Intel ANV headless swapchain loop: 20/20 frames, acquire/submit/present
  counters and 19 present intervals recorded.
- Proton Experimental detected; Proton-like environment passed through `velocity-launch`
  unchanged while real Vulkan smoke ran. No real D3D game title was available to test.
- AMD/NVIDIA and real DXVK/VKD3D-Proton titles remain pending hardware/workload validation.
