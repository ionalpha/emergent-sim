# Experiments

An experiment is a JSON file that says what to do to a world and what must be true afterwards. `sim_headless` runs it through the public C API only, prints a JSON verdict and exits with a code that agrees with the verdict. The same file gives the same verdict on every machine.

## Commands

```
sim_headless --experiment experiments/room.json --scene content/scenes/water_room/bundle.json
sim_headless --experiment experiments/wipe.json --scene content/scenes/water_room/bundle.json
sim_headless --experiment experiments/boil_pan.json --content content --scene room   # a content scene, by id
sim_headless --experiment FILE            # no --scene: the built-in default room
sim_headless --steps 600                  # the old fixed script, unchanged
ctest --preset windows -R "headless|replay"
python tools/guards/check.py
```

`--experiment` cannot be combined with `--steps` (the experiment owns its step count). `--scene` needs `--experiment`. With `--content DIR`, `--scene` is the id of a content scene (the room, with its hob and pan) instead of a bundle file. Either mistake is a usage error with exit 2.

## Exit codes and verdicts

| Exit | Verdict | Meaning |
|---|---|---|
| 0 | `pass` | every assertion held |
| 1 | `fail` | an assertion did not hold |
| 2 | `invalid` | the file, the scene or the command line was refused; nothing ran |
| 3 | `unsupported` | an assertion named something this build cannot measure |
| 4 | `error` | the world faulted or a step was refused while running |

When one run has several outcomes, the most serious wins: error, then fail, then unsupported, then pass. A step that is refused stops the run, and its status and message go into `errors`. An unreadable file prints an `invalid` verdict with the reason.

## Format `sim-experiment/1`

Every key not listed is refused. Duplicate keys are refused. Limits on the file: 1 MiB, depth 16, 100000 nodes.

| Key | Required | Meaning |
|---|---|---|
| `format` | yes | `"sim-experiment/1"` |
| `id` | yes | the file name without `.json`, lower case letters, digits and `_` |
| `mechanism` | for intake | snake_case name of what is being tested |
| `provenance` | for intake | `{author, source, license}`; license is `MIT` or `CC0-1.0` |
| `title`, `description`, `claim`, `exercises` | no | text for readers; `claim` is repeated in the verdict |
| `steps` | yes | ticks to run, 0 to `limits.max_steps` |
| `limits` | no | `max_steps` (up to 100000) and `max_total_steps` (up to 400000). Total counts the main run, every replay and every restore |
| `systems` | no | systems to report hashes for. Default: every system the world lists through `sim_world_system_name` |
| `scene_digest` | no | 16 hex digits. The run is invalid if the scene's digest differs |
| `seats` | no | up to 7 objects `{ "name": ... }`. Seat 0 is the world |
| `events` | no | inputs, see below |
| `assertions` | yes | 1 to 256 |

### Events

Each event has `tick` (0 to steps - 1), `seat` (a seat name, or `"world"`), `type` and an optional `seq` (integer of 1 or more, default is the position in the file). The file order is free. Inputs are applied in the order tick, kind, seat, seq, whatever order they were written or delivered in. Spawns are submitted first, so a move written before its spawn still works.

| `type` | Fields | Notes |
|---|---|---|
| `spawn` | `position` [x, y, z] metres | gives the seat a body. Not allowed for `world`. No `seq` |
| `move` | `move` [x, z], `yaw` radians, `flags` array of `jump`, `sprint` | per seat and tick at most 4; the highest `seq` wins |
| `shake` | `strength` 0 to 20 | per seat and tick at most 2; they add. `world` may shake the room |
| `wipe` | none | at most 1 per seat and tick. Needs a body |
| `hob` | `on` 1 or 0 | the seat's character switches the room's hob on or off (`sim_world_input_hob`). At most 1 per seat and tick. Needs a body, a world with a hob prop, and a character within the hob's reach |

A seat acting before its spawn tick, or twice spawned, is refused. Anything past a limit is refused, never dropped.

### Assertions

Common fields: `id`, `kind`, `evidence`, and `at` (a tick from 0 to steps, default `steps`).

| `evidence` | Meaning |
|---|---|
| `determinism` | the same inputs give the same hashes. A failure is a bug in the simulation |
| `measured` | an exact integer from `sim_world_measure`. Fixed point and milligram values, no floats |
| `observed` | a float read from the world. It states what was seen and is compared with a tolerance you choose |

Kinds:

| `kind` | Evidence | Fields |
|---|---|---|
| `replay_matches` | determinism | none. A fresh world fed the recorded history must end with equal hashes at every tick |
| `restore_matches` | determinism | `at`, `steps`. A fresh world is restored from the checkpoint at `at`, stepped `steps` ticks and compared with the original at every tick |
| `measure` | measured | `key`, `op`, integer `value`, optional integer `tolerance` (with `within`) |
| `heat_total` | measured | `op`, `value` |
| `object_count` | measured | `op`, `value` |
| `character` | observed | `seat`, `field`, `op`, `value` |
| `object_pose` | observed | an object id, `field`, `op`, `value` |

`op` is one of `eq`, `ne`, `lt`, `le`, `gt`, `ge`, `within`. Measure keys include `towel_mg`, `air_mg`, `glass_mg`, `water_mg`, `exported_mg`, `energy_mj`, `evaporated_mg`, `evaporated_mg:<id>`, `boiling:<id>`, `water_mc:<id>`, `temperature_mc:<id>`, `humidity_permille`, `condensed_mg`, `absorbed_mg`, `wiped_mg` and `holder:<id>`. A key may hold letters, digits, `_` and `:`. An unknown key is `unsupported`.

## Checkpoints

A checkpoint holds the version, the rules tag (`headless-replay-1`), the scene digest, the tick, the state hash, every system's hash, the seats and the canonical event list. Restoring builds a fresh world, replays the events, and checks that the hashes at the checkpoint tick equal the stored ones. A different version, rules tag, scene or hash is refused and nothing is returned. Text form is stable: the same checkpoint always serialises to the same bytes.

## Verdict `sim-verdict/1`

```
{"format":"sim-verdict/1","experiment":"room","claim":"...","verdict":"pass",
 "scene":"<digest>","steps":120,"total_steps":355,"hash":"<final state hash>",
 "system_hashes":{"heat":"...","characters":"...","rigid_bodies":"...","moisture":"..."},
 "measures":{"towel_mg":0,"air_mg":141600,"glass_mg":32400,"water_mg":174000,"energy_mj":0,"exported_mg":0},
 "assertions":[{"id":"...","evidence":"measured","at":0,"status":"pass","op":"eq","expected":30000,"observed":30000}],
 "evidence":{"determinism":2,"measured":2,"observed":1},"errors":[]}
```

`scene` is the world's state hash at creation, so two runs of one scene compare equal. `system_hashes` lists every system the world reports, which includes moisture. A failed assertion carries a `detail` with the first differing system and tick.

## Contributing an experiment

Add `experiments/<id>.json` with `mechanism` and `provenance`. Intake (`tools/intake/evaluate.py`) runs `sim_headless --experiment FILE --scene content/scenes/water_room/bundle.json` and accepts the file when the exit code agrees with the verdict. Write at least one `measured` or `determinism` assertion. An experiment made only of `observed` assertions says what happened, not that it is right.

## Tests

`tests/replay/replay_tests.cpp` covers shuffled delivery, seat ownership, duplicate limits, restore at contact followed by 600 steps, incompatible checkpoint versions, malformed files and the limits. The CLI is covered by the `headless.*` CTest entries.

## Boil a pan dry

`experiments/boil_pan.json` switches the room's hob on at tick 0 under a 250 g pan. Measured on the shipped room:

| What | Tick | Time |
|---|---|---|
| first step the water boils (`boiling:pan` = 1, `water_mc:pan` = 100000) | 9089 | 151.5 s |
| last step with water in the pan (`holder:pan` > 0) | 35641 | 594.0 s |
| pan dry (`holder:pan` = 0) | 35642 | 594.0 s |
| room humidity at that tick (`humidity_permille`) | 35642 | 1011, which is also the peak of the run (the moisture test samples every step) |

The dry step moved from 35640 to 35641 when the window blind's wooden rail joined the room: like every placed prop it trades heat with the air, which delays the last milligram by one step. Without the rail the run still dries at 35640. It moved again, to 35642, when the desk fan became three steel bodies (base, head and rotor) for the same reason; the boil step and the peak humidity did not move. A hand calculation gives 151.5 s to boil and about 425 s for the boil-off; the run takes about 442 s, within the 5% the test allows. Run it with `sim_headless --experiment experiments/boil_pan.json --content content --scene room`, or `ctest --preset windows -R "headless.boil_pan|moisture.boiling"`.
