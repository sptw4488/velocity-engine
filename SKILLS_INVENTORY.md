# Skills Inventory

Skill directories found:
- `~/.config/opencode/skills/` (large shared set)
- `~/.agents/skills/` (same shared set)
- `~/.claude/skills/` (same shared set)
- `.opencode/skills/` (empty)
- `.agents/skills/` (empty)

Relevant skills identified (not all loaded; loaded on demand):
- `cmake` — build system structure, targets, sanitizers, presets.
- `dynamic-linking` — shared library sonames, `dlsym(RTLD_NEXT)`, LD_PRELOAD.
- `elf-inspection` — ELF/symbol/linker inspection for layer and preload artifacts.
- `test-driven-development` — test-first approach for diagnostics modules.
- `verification-before-completion` — evidence-based completion checks.
- `valgrind` / `address-sanitizer` — memory error validation (later phases).
- `hardware-counters`, `linux-perf` — perf_event_open and PMU work (Phase 2).
- `concurrency-debugging`, `tracing-profilers` — thread safety/stress testing (Phase 4/5).
- `security-review` — bounds/safety review of preload hooks (later).
- `systematic-debugging` — debugging protocol.

Rejected/not applicable: Rust/Kernel/eBPF/Web/Python/PostgreSQL/3D skills; no skill recommendation conflicts with the spec were identified.
