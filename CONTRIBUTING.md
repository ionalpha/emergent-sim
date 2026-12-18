# Contributing

Thanks for looking. Experiments, bug reports and code are all welcome, from people and from AI agents alike.

## Before you write code

- **A reproducible experiment** can be a data-only pull request. Copy [the room example](experiments/room.json), give it a new ID and follow the [runner guide](docs/experiments.md). Keep the starting scene fixed and change one input. Include an observation that would fail if the interaction stopped working.
- **A surprising failure** belongs in an issue. Attach the smallest experiment that reproduces it, the runner report and the revision. Preserve the prediction when the result disagrees. Explain whether you have a measurement, a qualitative observation or a gameplay preference. Include units, source and tolerance for a measurement.
- **A bug:** open an issue with the steps, what you expected, and what happened. If you can, attach the state hash the Godot host or `sim_headless` printed.
- **A larger change** (a new system, a new dependency, a change to the C API): open an issue first so we can agree on the approach before you spend time on it.

## Setting up

You need CMake 3.28+, Git, Python 3.8+, and Visual Studio 2022 on Windows or a C++20 compiler and Ninja on Linux.

```
cmake -P tools/bootstrap.cmake
cmake --preset windows && cmake --build --preset windows
ctest --preset windows
```

Use `linux` in place of `windows` on Linux. Bootstrap downloads the pinned Godot and Slang and installs a pre-push hook that runs the repository guards.

## The rules

[AGENTS.md](AGENTS.md) has all of them: where code goes, what may include what, how systems share data, how to keep the simulation deterministic, and what every pull request needs. The short version:

- `sim/` never contains engine code, and systems never include each other.
- Every change comes with a test; every bug fix with a test that failed before it.
- Same inputs, same state hash, on every machine.

## How we evaluate contributions

The automated runner supplies evidence. Maintainers decide which predictions belong in the regression suite. Keep changes to the evaluator, expectations and implementation separately reviewable. For a new rule, name a second object or experiment that can use it. For a new material, show how an existing rule responds when you change just one property.

| Change | Evidence for review |
|---|---|
| Experiment | Starting scene, actions, prediction and a control |
| Material or scene | Stable IDs, units, references, resource use and an example |
| Art or sound | Source, license and a way to see or hear it in the room |
| System or kernel | [Interaction contract](docs/contracts.md), conservation or behavior test, replay and cost measurements |
| Build, guards or workflow | Review of permissions, dependencies and tests that exercise the new checks |

Use the trusted base version of the evaluator for incoming data. Keep unreviewed code away from credentials and privileged runners. A passing report covers only the specified case.

## Pull requests

Fill in the template. CI runs the guards on every pull request. A maintainer can also start the full build, which tests on Windows and Linux and checks both platforms end on the same state hash. A reviewer reads every change before it merges.
