## What

<!-- What this pull request changes. -->

## Why

<!-- What was wrong or missing, and why this is the fix. -->

## Pictures

<!-- If this changes what the room shows or does: before and after stills, and a GIF when something moves or toggles, attached here by dragging them into this description, never committed (see AGENTS.md). Otherwise delete this section. -->

## How to verify

<!-- Commands a reviewer can run and what they should see. Name the tests you added. For a bug fix, say that the new test failed before the fix. -->

## Checklist

- [ ] `ctest` passes locally, GPU tests included if this touches a kernel or `sim/compute.h`
- [ ] New simulation state is hashed (`hashState`) and covered by a determinism test
- [ ] Anything a player or script can now do arrives as an input naming its actor, and the system's `**Multiplayer:**` entry says which seat may send it (`docs/multiplayer.md`)
- [ ] Public API changes are documented in the header and in the system's README.md
- [ ] No new dependency, or the reason is given above and it is pinned in `cmake/Versions.cmake`
