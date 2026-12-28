# Skill Usage Log

| Skill | When used | Influence |
|-------|-----------|-----------|
| cmake | Phases 1, 5, 11 | Target-first CMake, optional Vulkan/X11/EGL discovery, generated manifests, install rules, sanitizer options, test labels. |
| dynamic-linking | Phases 1, 4, 5, 11 | Shared library soname/versioning, `dlsym(RTLD_NEXT)` interposition, recursion guards, protected visibility to avoid symbol preemption. |
| elf-inspection | Phases 1, 5 | `nm -D`, `ldd`, `readelf -d` checks on `libvelocity.so` and `libVkLayer_velocity.so`. |
| test-driven-development | Phases 1–11 | Parser/config/stats unit tests, CLI smoke, fixture tests, real graphics/Proton/install lifecycle tests. |
| verification-before-completion | All phases | Fresh build + ctest evidence before completion claims; explicit hardware pending list. |
| hardware-counters | Phase 11 | Guided optional per-thread `perf_event_open` software counters and permission-denial reporting. |
| address-sanitizer | Phase 11 | ASan/UBSan CI job and local validation; documented `verify_asan_link_order=0` for LD_PRELOAD tests. |
| valgrind (principles) | Phase 11 | Bounded buffers/ownership review for new instrumentation and tests. |
| security-review (principles) | Phase 4/5/11 | Recursion protection, bounded buffers, no blocking work in hooks, observational-only layer, no global modifications. |

Note: skills are read on demand; original skill files are never modified.
