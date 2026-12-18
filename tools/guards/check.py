#!/usr/bin/env python3
"""Repository guards: the structural rules a compiler cannot see.

    python tools/guards/check.py            check the whole tree
    python tools/guards/check.py --root DIR check another tree (the selftests use this)

Exit code 0 if clean, 1 with one line per violation otherwise. Python standard library only.

Rules (AGENTS.md explains why each exists):
  engine-free     nothing under sim/ includes an engine or any third-party header, except a
                  system including a library its system.cmake declares in LINK
  layers          core/ includes only core/; scene/ only core/, scene/ and the public API;
                  world/ those and world/; a system those and its own directory; a generator
                  core/, scene/, the public API and its own directory; public headers only
                  each other
  no-cross-system a system never includes another system, a generator never another generator,
                  and neither includes the other kind
  hosts-public    hosts/ and tests/ reach the simulation only through sim/include/sim/*.h
  content-id      every .json under content/ has a unique top-level "id"; references use the
                  id, never the path, so content folders can be reorganised freely
  content-files   a binary file under content/ is stored with Git LFS (.gitattributes) and has a
                  SOURCE.md beside it saying where it came from and under what license
  contracts       the OWNS/READS/SNAPSHOTS/EMITS/CONSUMES/AFTER each system.cmake declares form one
                  consistent graph: unique writers, providers, phase-safe emission, no cycles
                  (tools/guards/contracts.py, docs/contracts.md)
  determinism     sim/ code avoids sources of run-to-run or machine-to-machine difference
  system-layout   every system has system.cmake, README.md and tests/, and no include/ dir;
                  every generator has README.md and tests/; a system's README.md has a
                  **Multiplayer:** entry (docs/multiplayer.md says what it covers)
  deferred-work   no TODO/FIXME/XXX/HACK markers; open an issue instead
  whitespace      LF line ends, no tabs in code, no trailing spaces, final newline

A line may opt out of one rule with a trailing comment naming the rule and a reason:
    std::call_once(...); // guard: allow determinism (runs once, before any step)
"""

from __future__ import annotations

import argparse
import fnmatch
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import contracts  # noqa: E402

CODE_EXTS = {".c", ".cc", ".cpp", ".h", ".hpp", ".slang"}
TEXT_EXTS = CODE_EXTS | {".cmake", ".txt", ".py", ".md", ".json", ".yml", ".yaml", ".gd", ".tscn", ".godot",
                         ".gdextension", ".cfg"}
NO_TAB_EXTS = CODE_EXTS | {".cmake", ".txt", ".py", ".yml", ".yaml"}
SKIP_DIRS = {".git", ".deps", "build", "out", ".godot", ".vs", ".vscode", ".idea", "bin"}

# Headers from the C and C++ standard libraries.
STD_HEADERS = set("""
algorithm any array atomic bit bitset cassert cctype cerrno cfloat charconv chrono cinttypes climits cmath
compare concepts cstddef cstdint cstdio cstdlib cstring ctime cwchar deque exception functional initializer_list
iomanip ios iosfwd iostream istream iterator limits list map memory memory_resource mutex new numbers numeric
optional ostream queue random ranges ratio set span sstream stack stdexcept string string_view system_error
thread tuple type_traits typeinfo unordered_map unordered_set utility variant vector version
assert.h ctype.h errno.h float.h inttypes.h limits.h math.h stdbool.h stddef.h stdint.h stdio.h stdlib.h
string.h
""".split())

# Standard headers only a host may use: reading files is the host's job, never the simulation's.
HOST_ONLY_STD_HEADERS = {"filesystem", "fstream"}

# Patterns that make results depend on the machine, the clock or the run.
DETERMINISM_BANS = [
    (re.compile(r"\b(?:std::)?s?rand\s*\("), "rand(): use a seeded generator that is part of the state"),
    (re.compile(r"\brandom_device\b"), "std::random_device is not reproducible"),
    (re.compile(r"\bstd::chrono\b|\b(?:std::)?(?:time|clock)\s*\("), "wall-clock time must not affect the simulation"),
    (re.compile(r"\bunordered_(?:map|set|multimap|multiset)\b"),
     "unordered containers iterate in an unspecified order; use a sorted or indexed container"),
    (re.compile(r"\bstd::(?:thread|async|jthread)\b"), "threads in the step need a deterministic join order; discuss first"),
    (re.compile(r"\bgetenv\s*\("), "the environment must not affect the simulation"),
    (re.compile(r"\b(?:std::)?(?:sin|cos|tan|asin|acos|atan|atan2|sinh|cosh|tanh|exp|exp2|expm1|log|log2|log10|"
                r"log1p|pow|cbrt|hypot|erf|tgamma)f?\s*\("),
     "transcendental functions differ between C libraries; use + - * / sqrt, a table, or fixed point"),
    (re.compile(r"\bstd::fma\b|\bfmaf?\s*\("), "fused multiply-add rounds differently from a*b+c"),
    (re.compile(r"\blong\s+double\b"), "long double has a different size per compiler"),
]

DEFERRED = re.compile(r"\b(?:TODO|FIXME|XXX|HACK)\b")
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')
ALLOW = re.compile(r"guard:\s*allow\s+([a-z-]+)\s*\(([^)]+)\)")
CONTENT_ID = re.compile(r"[a-z][a-z0-9_]*")
# Directories under sim/ that hold self-contained units (a system, a generator) which may include
# their own files but never another unit's.
UNIT_AREAS = {"systems", "gen"}
# The README entry in which a system says how it behaves with several players (docs/multiplayer.md).
MULTIPLAYER_ENTRY = re.compile(r"^- \*\*Multiplayer:\*\*\s*\S", re.M)


class Checker:
    def __init__(self, root: Path):
        self.root = root
        self.problems: list[str] = []
        self.systems = self._systems()

    # ---- helpers ------------------------------------------------------------------------------

    def _systems(self) -> dict[str, set[str]]:
        """System name -> the third-party libraries its system.cmake declares in LINK."""
        out: dict[str, set[str]] = {}
        base = self.root / "sim" / "systems"
        if not base.is_dir():
            return out
        for d in sorted(p for p in base.iterdir() if p.is_dir()):
            links: set[str] = set()
            cm = d / "system.cmake"
            if cm.is_file():
                decl = contracts.parse_declaration(d.name, cm)
                if decl:
                    links = {w.split("::")[0] for w in decl.get("LINK")}
            out[d.name] = links
        return out

    def report(self, path: Path, line: int, rule: str, message: str) -> None:
        rel = path.relative_to(self.root).as_posix()
        where = f"{rel}:{line}" if line else rel
        self.problems.append(f"{where}: [{rule}] {message}")

    def files(self):
        for p in sorted(self.root.rglob("*")):
            if not p.is_file():
                continue
            parts = p.relative_to(self.root).parts
            if any(part in SKIP_DIRS for part in parts[:-1]):
                continue
            yield p

    @staticmethod
    def allowed(line: str, rule: str) -> bool:
        m = ALLOW.search(line)
        return bool(m and m.group(1) == rule and m.group(2).strip())

    # ---- rules --------------------------------------------------------------------------------

    def check_layout(self) -> None:
        for name in self.systems:
            d = self.root / "sim" / "systems" / name
            for required in ("system.cmake", "README.md"):
                if not (d / required).is_file():
                    self.report(d, 0, "system-layout", f"system {name} has no {required}")
            readme = d / "README.md"
            if readme.is_file() and not MULTIPLAYER_ENTRY.search(readme.read_text("utf-8")):
                self.report(readme, 0, "system-layout",
                            f"system {name}'s README.md has no '- **Multiplayer:**' entry (see docs/multiplayer.md)")
            if not (d / "tests").is_dir():
                self.report(d, 0, "system-layout", f"system {name} has no tests/ directory")
            if (d / "include").exists():
                self.report(d, 0, "system-layout",
                            f"public headers go in sim/include/sim/{name}.h, not {name}/include/")
        gen = self.root / "sim" / "gen"
        if gen.is_dir():
            for d in sorted(p for p in gen.iterdir() if p.is_dir()):
                if not (d / "README.md").is_file():
                    self.report(d, 0, "system-layout", f"generator {d.name} has no README.md")
                if not (d / "tests").is_dir():
                    self.report(d, 0, "system-layout", f"generator {d.name} has no tests/ directory")
        public = self.root / "sim" / "include" / "sim"
        if public.is_dir():
            for h in sorted(public.glob("*.h")):
                if h.stem not in {"sim", "compute", "scene"} and h.stem not in self.systems:
                    self.report(h, 0, "system-layout",
                                f"public header {h.name} names no system (expected sim.h, compute.h, scene.h or <system>.h)")

    def check_include(self, path: Path, rel: tuple[str, ...], lineno: int, line: str, kind: str, target: str) -> None:
        top = rel[0]
        if top == "sim":
            self.check_sim_include(path, rel, lineno, line, kind, target)
            return
        if top not in ("hosts", "tests"):
            return
        if kind == '"':
            first = target.split("/")[0]
            if (first in ("core", "scene", "world", "systems", "gen") or target.startswith("..")) \
                    and not self.allowed(line, "hosts-public"):
                self.report(path, lineno, "hosts-public",
                            f'"{target}": hosts and tests use only the public API (sim/*.h)')
        elif rel[:2] == ("hosts", "headless") and target not in STD_HEADERS | HOST_ONLY_STD_HEADERS \
                and not self.allowed(line, "engine-free"):
            self.report(path, lineno, "engine-free", f"<{target}>: the headless host links only the simulation")

    def check_sim_include(self, path: Path, rel: tuple[str, ...], lineno: int, line: str, kind: str, target: str) -> None:
        area = rel[1] if len(rel) > 1 else ""
        unit = rel[2] if area in UNIT_AREAS and len(rel) > 3 else None
        system = unit if area == "systems" else None
        in_tests = unit is not None and len(rel) > 4 and rel[3] == "tests"

        if kind == "<":
            if target in STD_HEADERS:
                if area == "include" and not target.endswith(".h"):
                    self.report(path, lineno, "layers", f"<{target}>: public headers are C; use <stdint.h> and friends")
                return
            lib = target.split("/")[0]
            if in_tests and target.startswith("doctest/"):
                return
            if system and lib in self.systems.get(system, set()):
                return
            if not self.allowed(line, "engine-free"):
                self.report(path, lineno, "engine-free",
                            f"<{target}>: sim/ may include only standard headers"
                            + (f", and libraries in {system}'s LINK" if system else ""))
            return

        first = target.split("/")[0]
        if target.startswith("..") or first in UNIT_AREAS:
            if not self.allowed(line, "no-cross-system"):
                self.report(path, lineno, "no-cross-system",
                            f'"{target}": systems and generators never include each other; '
                            "share through world/ or scene/")
            return
        support = {"support"} if in_tests else set()
        allowed_roots = {
            "include": {"sim"},
            "core": {"core"},
            "scene": {"core", "scene", "sim"},
            "world": {"core", "scene", "world", "sim"},
            "systems": {"core", "scene", "world", "sim"} | support,
            "gen": {"core", "scene", "sim"} | support,
        }.get(area, {"sim"})
        if first in allowed_roots:
            if first == "sim" and not re.fullmatch(r"sim/[a-z_]+\.h", target):
                self.report(path, lineno, "layers", f'"{target}": the public API is sim/<name>.h')
            return
        if unit:
            unit_dir = (self.root / "sim" / area / unit).resolve()
            for candidate in (path.parent / target, unit_dir / target):
                c = candidate.resolve()
                if c.is_file() and unit_dir in c.parents:
                    return
        if not self.allowed(line, "layers"):
            self.report(path, lineno, "layers", f'"{target}": {area or "this file"} may include only '
                        + ", ".join(sorted(f"{r}/" for r in allowed_roots)) + (" and its own files" if unit else ""))

    def check_file(self, path: Path) -> None:
        rel = path.relative_to(self.root).parts
        ext = path.suffix.lower()
        if ext not in TEXT_EXTS and path.name not in {"CMakeLists.txt", ".gitignore", ".gitattributes", "pre-push"}:
            return
        raw = path.read_bytes()
        if b"\r\n" in raw:
            self.report(path, 0, "whitespace", "CRLF line ends; the repository uses LF")
        if raw and not raw.endswith(b"\n"):
            self.report(path, 0, "whitespace", "no newline at end of file")
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            self.report(path, 0, "whitespace", "not UTF-8")
            return

        sim_code = rel[0] == "sim" and ext in CODE_EXTS - {".slang"} and "tests" not in rel
        guard_self = rel[:2] == ("tools", "guards")
        for lineno, line in enumerate(text.splitlines(), 1):
            if line != line.rstrip():
                self.report(path, lineno, "whitespace", "trailing whitespace")
            if "\t" in line and ext in NO_TAB_EXTS:
                self.report(path, lineno, "whitespace", "tab character; indent with spaces")
            if not guard_self and DEFERRED.search(line) and not self.allowed(line, "deferred-work"):
                self.report(path, lineno, "deferred-work", "deferred-work marker; open an issue and link it instead")
            if ext in CODE_EXTS - {".slang"}:
                m = INCLUDE.match(line)
                if m:
                    self.check_include(path, rel, lineno, line, m.group(1), m.group(2))
            if sim_code:
                code = line.split("//")[0]
                for pattern, why in DETERMINISM_BANS:
                    if pattern.search(code) and not self.allowed(line, "determinism"):
                        self.report(path, lineno, "determinism", why)

    def lfs_patterns(self) -> list[str]:
        attributes = self.root / ".gitattributes"
        if not attributes.is_file():
            return []
        patterns = []
        for line in attributes.read_text("utf-8").splitlines():
            parts = line.split()
            if len(parts) > 1 and not parts[0].startswith("#") and "filter=lfs" in parts[1:]:
                patterns.append(parts[0])
        return patterns

    def check_content(self) -> None:
        base = self.root / "content"
        if not base.is_dir():
            return
        lfs = self.lfs_patterns()
        ids: dict[str, Path] = {}
        for p in sorted(base.rglob("*")):
            if not p.is_file():
                continue
            ext = p.suffix.lower()
            if ext == ".json":
                try:
                    data = json.loads(p.read_text("utf-8"))
                except (ValueError, UnicodeDecodeError) as e:
                    self.report(p, 0, "content-id", f"not valid JSON: {e}")
                    continue
                ident = data.get("id") if isinstance(data, dict) else None
                if not isinstance(ident, str) or not CONTENT_ID.fullmatch(ident):
                    self.report(p, 0, "content-id", 'needs a top-level "id" of lowercase letters, digits and '
                                "underscores; references use the id, never the path")
                elif ident in ids:
                    first = ids[ident].relative_to(self.root).as_posix()
                    self.report(p, 0, "content-id", f'id "{ident}" is already used by {first}')
                else:
                    ids[ident] = p
            elif ext in TEXT_EXTS:
                continue
            elif not any(fnmatch.fnmatch(p.name, pattern) for pattern in lfs):
                self.report(p, 0, "content-files",
                            f"{p.name}: binary content is stored with Git LFS; add *{ext} to .gitattributes")
            elif not (p.parent / "SOURCE.md").is_file():
                self.report(p, 0, "content-files",
                            "no SOURCE.md beside it saying where it came from and under what license")

    def check_contracts(self) -> None:
        for decl, message in contracts.check(contracts.load(self.root)):
            path = decl.path if decl else self.root / "sim" / "systems"
            self.report(path, 0, "contracts", message)

    def run(self) -> list[str]:
        self.check_layout()
        self.check_contracts()
        self.check_content()
        for p in self.files():
            self.check_file(p)
        return self.problems


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    args = ap.parse_args()
    problems = Checker(args.root.resolve()).run()
    for p in problems:
        print(p)
    if problems:
        print(f"guards: {len(problems)} problem(s). See AGENTS.md, Guards.", file=sys.stderr)
        return 1
    print("guards: clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
