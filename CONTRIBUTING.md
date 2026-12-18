# Contributing

Thanks for looking. Experiments, bug reports and code are all welcome, from people and from AI agents alike.

## Before you write code

- **An idea or an experiment:** open an issue. Say what you would change in the room, what you expect to happen, and what result would show the model is wrong.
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

## Pull requests

Fill in the template. CI runs the guards on every pull request. A maintainer can also start the full build, which tests on Windows and Linux and checks both platforms end on the same state hash. A reviewer reads every change before it merges.
