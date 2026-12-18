# Multiplayer

Several people in the same room, each on their own machine, seeing the same towel dry at the same rate. This page is the model every system and host is built to. Multiplayer does not run yet. Everything in `sim/` is written so that it can, and every change keeps it that way.

If you are adding a system, read [The rules for a system](#the-rules-for-a-system). If you are working on a host or on networking, read all of it.

## The model: share inputs, not state

Every machine runs the whole simulation. Machines send each other inputs, never simulation state. Because the simulation is deterministic, the same inputs at the same steps give the same world on every machine.

We chose this over sending state because of what the simulation holds. A room is a heat grid, rigid bodies, characters, and later water in every cell and every cloth. Sending all of that many times a second costs far more bandwidth than sending what each player pressed, and it grows with every system we add. Inputs stay small however deep the room gets. The determinism this depends on is already a rule for replays and bug reports, and CI already checks it on two platforms.

What crosses the network:

| Message | When | Size |
|---|---|---|
| **Inputs** | Every step, from each player, stamped with the step they apply on | bytes per player per step |
| **State hash** | Every few steps, from each machine | 8 bytes |
| **Snapshot** | When someone joins, or when a hash disagrees | the whole world, once |

Nothing else. A system never sends its own messages, and nothing in `sim/` knows the network exists.

## Sessions, seats and authority

- **A session** is one shared world: a scene, its content, a seed and the players in it. Every machine in the session must hold identical content; the session starts by comparing a hash of it.
- **A seat** is one player's place in the session. A seat controls a set of actors (normally one character). The world refuses an input whose seat does not control its actor, so one player can never drive another's character, by mistake or on purpose.
- **The host** is the one machine the others agree to follow. It assigns seats, decides which step each input applies on, sends snapshots to joiners and settles a disagreement. It runs the same simulation as everyone else and computes nothing on the others' behalf. A dedicated server is the headless host acting as host with no player of its own.
- **World inputs** (`SIM_NO_OBJECT` as the actor: scripts, scenario events) come from the host only.

## Steps and inputs

The simulation advances in fixed steps. In a session:

1. A player's input is stamped with the step it is for, a few steps ahead of now (the input delay), and sent to the host.
2. The host forwards each step's inputs to everyone in a fixed order: by seat, then by the order that seat sent them. Arrival order never decides anything.
3. A machine steps the world to step N only once it holds every seat's inputs for step N. A seat with nothing to do sends an empty input, so silence and a lost packet are never confused.

With an input delay of three or four steps at 60 Hz, a shared session feels responsive on ordinary connections, and the host draws the player's own character ahead of the simulation so movement feels immediate (see [Hosts](#hosts)). Rollback (simulate ahead on guessed inputs, rewind when the real ones arrive) is the next step if delay is not enough. It needs nothing new from systems: it is the snapshot below, taken and restored every step, so a fast snapshot keeps that option open.

## Snapshots

A snapshot is the whole world as bytes. Loading it gives a world with the same hash that steps identically. One format serves four jobs:

- **Join:** a new player loads the host's snapshot, then follows inputs from that step.
- **Resync:** a machine whose hash disagrees loads the host's snapshot instead of leaving the session.
- **Save:** a saved session is a snapshot on disk.
- **Rollback**, if we add it.

The rule that makes this cheap to keep: **a system snapshots exactly what it hashes.** `hashState` already has to cover every byte that can change a later step; the snapshot writes those same bytes and reads them back. A test per system takes a snapshot, loads it into a fresh world, and checks that both worlds keep the same hash for the next few hundred steps.

## Finding a desync

Machines compare the world hash every few steps. When two disagree, each machine's per-system hashes for that step name the system that diverged, and the recorded inputs reproduce it offline in the headless host. A desync is a determinism bug in that system: fix it there and add the recorded inputs as a test. Resyncing from a snapshot keeps the session alive meanwhile; it never replaces the fix.

## Kinds of state

Every piece of state a system or host keeps is one of these. A system's README says which of its state is which.

| Kind | Where it lives | Example | On the network |
|---|---|---|---|
| **Simulated** | in `sim/`, hashed and snapshotted | cell temperatures, body velocities, a character's grounded flag | never sent; every machine computes it |
| **Derived** | in the host, computed from simulated state | drawn poses blended between steps, steam particles from a hot wet cell, the sound of a crate landing | never sent; every machine derives it |
| **Local** | in the host, never read by `sim/` | the camera, ghost mode, menus, the inspector | never sent |

Derived and local state may differ between machines, and that is fine: they change what a player sees, never what happens. If two players must agree on something, it is simulated state.

## The rules for a system

1. **Change comes in through inputs.** Anything a player or script does reaches the system as an input naming its actor. A system never reads devices, time or anything outside the world.
2. **Hash and snapshot the same bytes.** Every byte of private state that can change a later step goes into `hashState`, and the snapshot writes exactly those bytes.
3. **Ids, not pointers.** Objects are named by their `SimObjectId`, which is the same on every machine because objects are created in the same order. Never put an address, a handle from a library, or an allocation order that depends on the machine into state that other code reads.
4. **No machine-dependent behaviour.** The determinism rules in AGENTS.md apply. A GPU kernel gives the same bytes as its CPU twin on every vendor's hardware, so peers can run one on a GPU and the other on a CPU.
5. **Say it in the README.** The README's `**Multiplayer:**` entry names the system's inputs and who may send them, confirms its state is all simulated (or lists any host-side derived state it expects), and notes anything a joiner needs beyond the snapshot. The guards reject a system README without one.

## Hosts

A host already turns devices into inputs for the characters it controls and draws what the simulation reports. In a session it also:

- **Sends inputs, not calls.** Local input goes through the session to be stamped and ordered, never straight into the world, so the local player's input is treated exactly like a remote one.
- **Draws its own character ahead.** The host may predict its own player's character for drawing only, from the same movement inputs, and blend back when the real step arrives. This is derived state: the simulation never sees the prediction.
- **Supplies the transport.** Sockets, a platform's relay service or an in-process pipe for tests. The session code above it does not care which.

## Where the code goes

```
net/                 the session: seats, input stamping and ordering, hash checks, snapshot transfer.
                     Plain C++ and the public C API only; no engine, no sockets.
sim/                 as now (inputs in, state out), plus snapshot and per-system hashes.
hosts/<engine>/      the transport and the drawing, including drawing the local character ahead.
```

`net/` follows the same rules as a host: it reaches the simulation only through `sim/include/sim/`. That lets the whole session run in one process with two worlds and a pipe that delays, drops and reorders packets, which is how it is tested.

## What exists and what does not

| Piece | State |
|---|---|
| Deterministic step, state hash, Windows and Linux agree | built, checked in CI |
| Inputs name their actor and are validated | built |
| Inputs carry a seat and the step they apply on; applied in seat order | **not yet**: today an input applies at the next step in the order it was queued |
| Seats own actors; the world refuses an input from the wrong seat | **not yet** |
| Snapshot and load, one test per system | **not yet** |
| Per-system hashes readable through the C API | **not yet** (the world hash is) |
| Content hash at session start | **not yet** |
| `net/`: sessions, input exchange, hash checks | **not yet** |
| GPU kernels identical across GPU vendors | checked against the CPU on one machine only |

The proof of concept builds these in this order: stamped and seat-ordered inputs, snapshots, per-system hashes, then `net/` with two worlds in one process, then two headless processes over a real socket, then two Godot windows.
