#!/usr/bin/env python3
"""System contracts: what each system owns, reads, emits and consumes, checked as one graph.

    python tools/guards/contracts.py [--root DIR]

check.py runs the same code as its `contracts` rule, and cmake/SimSystem.cmake runs this file at
configure time, so a bad contract stops the build as well as the guards. docs/contracts.md
explains the model; the keywords are declared in each sim/systems/<name>/system.cmake.

Python standard library only.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

SCALAR_KEYS = {"NAME", "PHASE"}
LIST_KEYS = {"SOURCES", "KERNELS", "LINK", "TESTS", "ASPECTS"}
CONTRACT_KEYS = {"OWNS", "READS", "SNAPSHOTS", "EMITS", "CONSUMES", "AFTER"}
ALL_KEYS = SCALAR_KEYS | LIST_KEYS | CONTRACT_KEYS
IDENT = re.compile(r"[a-z][a-z0-9_]*")
CALL = re.compile(r"\bsim_system\s*\(", re.I)


@dataclass
class Declaration:
    name: str
    path: Path
    phase: int | None = None
    lists: dict[str, list[str]] = field(default_factory=dict)
    errors: list[str] = field(default_factory=list)

    def get(self, key: str) -> list[str]:
        return self.lists.get(key, [])


def strip_comments(text: str) -> str:
    """Removes CMake # comments. A # inside a quoted string is kept."""
    out = []
    for line in text.splitlines():
        quoted = False
        cut = len(line)
        for i, ch in enumerate(line):
            if ch == '"':
                quoted = not quoted
            elif ch == "#" and not quoted:
                cut = i
                break
        out.append(line[:cut])
    return "\n".join(out)


def parse_declaration(dir_name: str, path: Path) -> Declaration | None:
    """Reads the sim_system(...) call in a system.cmake. None if the file holds no call."""
    text = strip_comments(path.read_text("utf-8"))
    m = CALL.search(text)
    if not m:
        return None
    end = text.find(")", m.end())
    body = text[m.end():end if end >= 0 else len(text)]
    decl = Declaration(name=dir_name, path=path)
    if end < 0:
        decl.errors.append("sim_system( is never closed")
    key: str | None = None
    for word in body.split():
        if word in ALL_KEYS:
            key = word
            if key in decl.lists or (key == "PHASE" and decl.phase is not None):
                decl.errors.append(f"{key} given twice")
            decl.lists.setdefault(key, [])
        elif word.isupper() and word.replace("_", "").isalpha() and key != "LINK" and key not in {"SOURCES", "TESTS"}:
            decl.errors.append(f"unknown keyword {word}")
            key = None
        elif key is None:
            decl.errors.append(f"'{word}' is not under a keyword")
        else:
            decl.lists[key].append(word)
    names = decl.lists.get("NAME", [])
    if names and names[0] != dir_name:
        decl.errors.append(f"NAME {names[0]} must equal the directory name {dir_name}")
    phase = decl.lists.get("PHASE", [])
    if phase and phase[0].isdigit():
        decl.phase = int(phase[0])
    for key in CONTRACT_KEYS | {"ASPECTS"}:
        if key in decl.lists:
            if not decl.lists[key]:
                decl.errors.append(f"{key} names nothing")
            seen: set[str] = set()
            for item in decl.lists[key]:
                if not IDENT.fullmatch(item):
                    decl.errors.append(f"{key} {item}: names are lower_snake_case")
                elif item in seen:
                    decl.errors.append(f"{key} {item} is listed twice")
                seen.add(item)
    return decl


def load(root: Path) -> list[Declaration]:
    base = root / "sim" / "systems"
    out: list[Declaration] = []
    if base.is_dir():
        for d in sorted(p for p in base.iterdir() if p.is_dir()):
            cm = d / "system.cmake"
            if cm.is_file():
                decl = parse_declaration(d.name, cm)
                if decl:
                    out.append(decl)
    return out


def find_cycle(edges: dict[str, set[str]]) -> list[str] | None:
    """The first cycle in name order, as a closed path, or None. Depth first over sorted names."""
    state: dict[str, int] = {}
    stack: list[str] = []

    def visit(n: str) -> list[str] | None:
        state[n] = 1
        stack.append(n)
        for m in sorted(edges.get(n, ())):
            if state.get(m, 0) == 1:
                return stack[stack.index(m):] + [m]
            if state.get(m, 0) == 0:
                found = visit(m)
                if found:
                    return found
        stack.pop()
        state[n] = 2
        return None

    for n in sorted(edges):
        if state.get(n, 0) == 0:
            found = visit(n)
            if found:
                return found
    return None


def check(decls: list[Declaration]) -> list[tuple[Declaration | None, str]]:
    """Returns (system, message) for every broken contract. Rules:

    declared          every system names at least one contract keyword
    unique writer     a resource has one OWNS
    unique aspect     a prop.json aspect has one owner
    provider          every READS names an owned resource; every CONSUMES has an EMITS
    dead emission     every EMITS has a CONSUMES
    phase safety      an emitter runs strictly before each consumer, or the queue is cleared unread
    live reads        READS of a resource whose owner has not SNAPSHOTS it needs the owner strictly earlier
    snapshots         SNAPSHOTS needs OWNS; readers of a snapshot see the start of the step in any phase
    AFTER             names a real system with a strictly earlier phase
    cycles            no cycle among AFTER, live reads and emit/consume edges
    """
    problems: list[tuple[Declaration | None, str]] = []

    def bad(d: Declaration, msg: str) -> None:
        problems.append((d, msg))

    by_name = {d.name: d for d in decls}
    for d in decls:
        for e in d.errors:
            bad(d, e)
        if not any(k in d.lists for k in CONTRACT_KEYS):
            bad(d, f"{d.name} declares no contract; add OWNS, READS, EMITS, CONSUMES or AFTER "
                   f"(docs/contracts.md)")

    aspect_owners: dict[str, Declaration] = {}
    for d in decls:
        for a in d.get("ASPECTS"):
            if a in aspect_owners and aspect_owners[a] is not d:
                bad(d, f"aspect {a} is also owned by {aspect_owners[a].name}; an aspect has one owner")
                bad(aspect_owners[a], f"aspect {a} is also owned by {d.name}; an aspect has one owner")
            else:
                aspect_owners[a] = d

    owners: dict[str, Declaration] = {}
    snapshots: set[str] = set()
    emitters: dict[str, list[Declaration]] = {}
    consumers: dict[str, list[Declaration]] = {}
    for d in decls:
        for r in d.get("OWNS"):
            if r in owners:
                # Both sides are told: either file may be the one that is wrong.
                bad(d, f"resource {r} is also owned by {owners[r].name}; a resource has one writer")
                bad(owners[r], f"resource {r} is also owned by {d.name}; a resource has one writer")
            else:
                owners[r] = d
        for c in d.get("EMITS"):
            emitters.setdefault(c, []).append(d)
        for c in d.get("CONSUMES"):
            consumers.setdefault(c, []).append(d)
    for d in decls:
        for r in d.get("SNAPSHOTS"):
            if r not in d.get("OWNS"):
                bad(d, f"SNAPSHOTS {r}: only the owner of {r} can snapshot it")
            else:
                snapshots.add(r)

    edges: dict[str, set[str]] = {d.name: set() for d in decls}

    def phase(d: Declaration) -> int:
        return d.phase if d.phase is not None else 0

    for d in decls:
        for r in d.get("READS"):
            owner = owners.get(r)
            if owner is None:
                bad(d, f"READS {r}: no system OWNS {r}")
            elif owner is d:
                bad(d, f"READS {r}: {d.name} owns it; own state needs no declaration")
            elif r not in snapshots:
                if phase(owner) >= phase(d):
                    bad(d, f"READS {r} at phase {phase(d)} but {owner.name} writes it at phase {phase(owner)}; "
                           f"run later than {owner.name} or have it declare SNAPSHOTS {r}")
                edges[owner.name].add(d.name)
        for c in d.get("CONSUMES"):
            if c not in emitters:
                bad(d, f"CONSUMES {c}: no system EMITS {c}")
        for c in d.get("EMITS"):
            if c not in consumers:
                bad(d, f"EMITS {c}: no system CONSUMES {c}, so it would be cleared unread")
            for consumer in consumers.get(c, []):
                if consumer is d:
                    continue
                edges[d.name].add(consumer.name)
                if phase(d) >= phase(consumer):
                    bad(d, f"EMITS {c} at phase {phase(d)} but {consumer.name} consumes it at phase "
                           f"{phase(consumer)}; the world clears {c} after the step, so emit strictly "
                           f"before phase {phase(consumer)}")
        for a in d.get("AFTER"):
            dep = by_name.get(a)
            if dep is None:
                bad(d, f"AFTER {a}: no such system")
            elif phase(dep) >= phase(d):
                bad(d, f"AFTER {a}: {a} is at phase {phase(dep)}, {d.name} at {phase(d)}; "
                       f"a later system needs a higher PHASE")
            if dep is not None:
                edges[a].add(d.name)

    cycle = find_cycle(edges)
    if cycle:
        problems.append((by_name.get(cycle[0]), "dependency cycle: " + " -> ".join(cycle)))
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    root = ap.parse_args().root.resolve()
    problems = check(load(root))
    for d, msg in problems:
        where = d.path.relative_to(root).as_posix() if d else "sim/systems"
        print(f"{where}: [contracts] {msg}")
    if problems:
        print(f"contracts: {len(problems)} problem(s). See docs/contracts.md.", file=sys.stderr)
        return 1
    print("contracts: clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
