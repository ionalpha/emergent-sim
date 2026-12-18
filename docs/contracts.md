# System contracts and experiment intake

Two things live here: the contracts each simulation system declares about the data it shares, and the workflow that evaluates contributed experiments.

## System contracts

`sim/systems/<name>/system.cmake` may declare what a system owns and what it exchanges with others. Every system declares at least one keyword, and `tools/guards/contracts.py` checks all declarations as one graph. `cmake/SimSystem.cmake` runs it at configure time, and `tools/guards/check.py` runs it as the `contracts` rule (CTest label `guards`, CI).

| Keyword | Meaning |
|---|---|
| `OWNS r` | This system is the only writer of resource `r` (a field, a table, a set of rows). |
| `SNAPSHOTS r` | The owner of `r` publishes the start-of-step value to readers, so any phase may read it. Needs `OWNS r` in the same system. |
| `READS r` | Reads resource `r`, which another system owns. |
| `EMITS q` | Fills the per-step queue `q` (for example `pushes`). The world clears queues after every step. |
| `CONSUMES q` | Drains queue `q` while it steps. |
| `AFTER s` | Needs system `s` to have run first. |

Names are `lower_snake_case`. Resource and queue names are free text agreed between systems.

### What is rejected

| Rule | Example message |
|---|---|
| One writer per resource | `resource heat_field is also owned by moisture` (reported on both files) |
| Missing provider | `READS heat_feild: no system OWNS heat_feild`, `CONSUMES q: no system EMITS q` |
| Emission nobody reads | `EMITS q: no system CONSUMES q, so it would be cleared unread` |
| Phase-safe emission | An emitter must have a strictly lower `PHASE` than each consumer. A push made at phase 200 or later never reaches `rigid_bodies` (200) before the world clears it. |
| Live reads | `READS r` of a resource that is not snapshotted needs the owner at a strictly lower phase. Otherwise the reader sees a half-updated value, or last step's, depending on order. Either run later or have the owner declare `SNAPSHOTS r`. |
| Independent snapshots | A snapshot reader sees the start-of-step value in any phase, and adds no ordering edge, so two systems that read each other's snapshots are not a cycle. |
| `AFTER` | Names an existing system with a strictly lower phase. |
| Cycles | Among `AFTER`, live reads and emit/consume edges: `dependency cycle: alpha -> beta -> alpha`. |
| Syntax | Unknown keyword, repeated keyword, empty list, repeated name, bad name. |

Ties in `PHASE` still run in name order, but a contract that needs an order must use different phases.

### Proposed declarations for the existing systems

Every system must declare at least one contract keyword. A system with none is rejected (`moisture declares no contract`), because the graph cannot see it. The existing systems declare:

```
heat          100  OWNS heat_field SNAPSHOTS heat_field READS heater_switch
characters    150  READS heat_field EMITS pushes
rigid_bodies  200  OWNS drives plug_seated READS power_supply CONSUMES pushes
power         210  OWNS power_supply SNAPSHOTS power_supply READS plug_seated
heater        240  OWNS heater_switch SNAPSHOTS heater_switch EMITS contact_heat AFTER rigid_bodies
air           260  OWNS air_field READS drives AFTER rigid_bodies
moisture      250  OWNS moisture READS heat_field CONSUMES contact_heat AFTER rigid_bodies heat
```

A moisture system declares what it uses in the same way, for example `OWNS moisture` and `READS heat_field` (heat snapshots the field, so any phase may read it), and picks a phase that satisfies the table above. If it emits pushes (a wiped towel shoving something), its phase must be below 200.

## Experiment intake

Contributors add `experiments/<id>.json`. The headless host runs one with:

```
build/linux/hosts/headless/Release/sim_headless --experiment experiments/<id>.json --scene content/scenes/water_room/bundle.json
```

It prints one JSON object with a string `verdict` (`pass`, `fail`, `invalid`, `unsupported` or `error`) and exits 0 only for `pass`. `invalid`, `unsupported` and `error` are failures too. `tools/intake/evaluate.py` treats a missing verdict, or an exit code that disagrees with it, as a rejection.

Required fields in every contributed file, read by the intake and not by the runner:

```
"id": "<file name without .json>",
"mechanism": "<the rule or gap exercised, lower_snake_case>",
"provenance": {"author": "...", "source": "...", "license": "MIT"}
```

The licence is `MIT` or `CC0-1.0`.

### Trust model

`.github/workflows/experiments.yml` runs on `pull_request_target`, so the workflow, the evaluator and the runner binary all come from the base branch.

- The pull request is fetched as git objects and read as bytes. It is never checked out, built or executed. The workflow evaluates the exact commit in the event (`pull_request.head.sha`) and stops if the fetched ref is a different commit.
- The change listing is read first, with its size capped at 1 MiB. File contents are read only when the whole change is in scope (all new, at most 5), and a blob over 64 KiB is never read.
- Only regular files (mode 100644) are evaluated. A symlink, submodule or executable file goes to review.
- Every untrusted string (paths, ids, reasons) is reduced to a small safe character set before it goes into the markdown report or the run summary, so a path cannot inject links, HTML, mentions or headings.
- The runner is built with `-DSIM_BUILD_GODOT=OFF`: only `sim_headless` is needed.
- No secrets are used. The token is read-only and not persisted. The workflow comments on nothing, pushes nothing and merges nothing.
- No third-party actions are used, so nothing needs pinning. The workflow clones with plain git.
- Only new `experiments/<id>.json` files are evaluated, at most 5 per change, each at most 64 KiB, JSON nested at most 32 levels, with no duplicate keys, NaN or Infinity. An edit, deletion or rename (which could weaken an existing check) and any other path (native code, shaders, dependencies, build files, workflows, content, expected results) is routed to review and nothing runs.
- The runner starts with an empty environment, in an empty directory, with no stdin, a 60 s wall clock limit, 256 KiB of captured output and, on Linux, limits on CPU (60 s), memory (4 GiB), written file size (1 MiB), open files (64) and no core dump.
- Duplicates are caught by id and by a hash of the canonical content without `id`, `title`, `description` and `provenance`, against the base branch and within the change. Two files for one mechanism are allowed when they measure different things.
- A pass never merges anything. It means a person may now review the file.

### Reports

`intake-report/report.json` (machine) and `intake-report/report.md` (readable, with a reproduction command and the runner output for each failure) are uploaded as the `intake-report` artifact, and the readable one is added to the run summary.

Exit codes: 0 all passed and eligible, 1 an experiment is invalid, duplicate or failed, 2 needs review, 3 the evaluator itself failed.

### Running it locally

```
python tools/intake/test_evaluate.py
python -I tools/intake/evaluate.py --repo . --runner build/linux/hosts/headless/Release/sim_headless --head-dir . --out intake-report
```

The second command treats every `experiments/*.json` in your working tree that is not in the checked-out base as an addition.
