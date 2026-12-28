# Velocity Engine — Agent Guide

Read `PROJECT_SPEC.md` (source of truth) and `HANDOFF.md` before working.
Update `PROGRESS.md`, `ROADMAP.md`, and `HANDOFF.md` after every milestone.

Rules (permanent):
- Diagnostics-only is the default. Every optimization is opt-in, reversible, independently switchable, documented, and benchmarked.
- No FPS limiter, forced V-Sync, fake timing, blind affinity/clock/governor tweaks, global loader/allocator replacement, kernel modules, root requirement, network telemetry, or anti-cheat bypass.
- Never claim untested functionality works. Verify with build + tests and record exact results.
- Keep dependencies minimal. C17/C++20, CMake + Ninja, POSIX/Linux APIs.
- No hardware hardcoding: detect capabilities at runtime; missing capabilities degrade gracefully.
- User-level paths only: `~/.config/velocity-engine/`, `~/.local/state/velocity-engine/`, `~/.local/share/velocity-engine/`.
- Do not commit unless explicitly asked.
