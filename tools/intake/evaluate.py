#!/usr/bin/env python3
"""Evaluates data-only experiment contributions with the repository's own runner.

    python -I tools/intake/evaluate.py --repo . --runner "build/linux/hosts/headless/Release/sim_headless" \\
        --git-diff BASE_SHA HEAD_SHA --out intake-report

    python -I tools/intake/evaluate.py --repo . --runner ... --head-dir . --out intake-report

The script and the runner belong to the base branch. A contribution is read as bytes (from git
objects, or from a directory) and is never executed, imported or built: the only code that touches
it is the runner, started with --experiment, in an empty directory, with a scrubbed environment,
a time limit, an output limit and (on POSIX) CPU, memory, file size and descriptor limits. No
network, no secrets and no writes to the repository are used or needed.

A change is eligible only if every changed path is a NEW experiments/<id>.json. Edits, deletions,
renames and anything else (native code, shaders, workflows, content, an existing expectation) are
routed to review and not run. No verdict merges anything: a pass says "a person may now review
this", never "merge".

Exit codes: 0 every experiment passed and the change is eligible, 1 an experiment is invalid,
duplicate or failed, 2 the change needs review (nothing was run), 3 the evaluator itself failed.

Reports: <out>/report.json (machine) and <out>/report.md (readable, with a reproduction command).

Runner contract (see docs/contracts.md and the headless host): `--experiment FILE --scene FILE`
prints one JSON object with a string "verdict" ("pass", "fail", "invalid", "unsupported" or "error") and
exits 0 only for "pass".

Python standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from pathlib import Path

MAX_FILE_BYTES = 64 * 1024        # one experiment file
MAX_FILES = 5                     # new experiments in one change
MAX_JSON_DEPTH = 32
MAX_OUTPUT_BYTES = 256 * 1024     # runner stdout kept; the rest is dropped
RUN_TIMEOUT_S = 60                # wall clock per experiment
CPU_LIMIT_S = 60
MEMORY_LIMIT_BYTES = 4 * 1024 ** 3
FILE_LIMIT_BYTES = 1024 * 1024    # files the runner may write
OPEN_FILES_LIMIT = 64
MAX_DIFF_BYTES = 1024 * 1024      # git diff listing read; a larger change is not data-only
MAX_TEXT = 300                    # untrusted text kept in a report line
MAX_DIFF_BYTES = 1024 * 1024      # git diff listing read; a larger change is not data-only
MAX_TEXT = 300                    # untrusted text kept in a report line

NAME = re.compile(r"[a-z][a-z0-9_]{0,63}")
PATH = re.compile(r"experiments/([a-z][a-z0-9_]{0,63})\.json")
VERDICTS = {"pass", "fail", "invalid", "unsupported", "error"}
ALLOWED_LICENSES = {"MIT", "CC0-1.0"}
# Fields that describe an experiment but not what it measures; two files differing only here are one experiment.
DESCRIPTIVE = {"id", "title", "description", "provenance"}


class Rejected(Exception):
    """A file cannot be accepted; the message is shown to the contributor."""


def _no_duplicates(pairs):
    out = {}
    for k, v in pairs:
        if k in out:
            raise Rejected(f'duplicate key "{k}"')
        out[k] = v
    return out


def _depth(value, level=1):
    if level > MAX_JSON_DEPTH:
        raise Rejected(f"nested deeper than {MAX_JSON_DEPTH} levels")
    if isinstance(value, dict):
        for v in value.values():
            _depth(v, level + 1)
    elif isinstance(value, list):
        for v in value:
            _depth(v, level + 1)


def parse_strict(raw: bytes):
    """JSON with no duplicate keys, no NaN or Infinity, bounded size and depth."""
    if len(raw) > MAX_FILE_BYTES:
        raise Rejected(f"{len(raw)} bytes; the limit is {MAX_FILE_BYTES}")
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        raise Rejected("not UTF-8")

    def bad_constant(name):
        raise Rejected(f"{name} is not valid JSON")

    try:
        value = json.loads(text, object_pairs_hook=_no_duplicates, parse_constant=bad_constant)
    except RecursionError:
        raise Rejected(f"nested deeper than {MAX_JSON_DEPTH} levels")
    except ValueError as e:
        if isinstance(e, Rejected):
            raise
        raise Rejected(f"not valid JSON: {e}")
    if not isinstance(value, dict):
        raise Rejected("the top level must be an object")
    _depth(value)
    return value


def digest(doc: dict) -> str:
    """Hash of what the experiment measures: canonical JSON without the descriptive fields."""
    body = {k: v for k, v in doc.items() if k not in DESCRIPTIVE}
    return hashlib.sha256(json.dumps(body, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def check_fields(path: str, doc: dict) -> None:
    m = PATH.fullmatch(path)
    if not m:
        raise Rejected("the path must be experiments/<id>.json with a lowercase snake_case id")
    if doc.get("id") != m.group(1):
        raise Rejected(f'"id" must be "{m.group(1)}", the file name without .json')
    mech = doc.get("mechanism")
    if not isinstance(mech, str) or not NAME.fullmatch(mech):
        raise Rejected('"mechanism" must name the rule or gap the experiment exercises (lowercase snake_case)')
    prov = doc.get("provenance")
    if not isinstance(prov, dict):
        raise Rejected('"provenance" must be an object with author, source and license')
    for key in ("author", "source", "license"):
        val = prov.get(key)
        if not isinstance(val, str) or not val.strip() or len(val) > 200:
            raise Rejected(f'provenance.{key} must be a non-empty string of at most 200 characters')
    if prov["license"] not in ALLOWED_LICENSES:
        raise Rejected(f'provenance.license must be one of {sorted(ALLOWED_LICENSES)}')


@dataclass
class Change:
    status: str          # git name-status letter: A added, M modified, D deleted, R renamed ...
    path: str
    data: bytes | None   # content at the head, None when unavailable
    mode: str = "100644"  # git file mode at the head; only a regular, non-executable file is evaluated


@dataclass
class Result:
    path: str
    id: str | None = None
    mechanism: str | None = None
    state: str = "rejected"          # passed, failed, rejected, duplicate
    reason: str = ""
    verdict: dict | None = None
    seconds: float = 0.0
    reproduce: str = ""


@dataclass
class Report:
    outcome: str = "needs_review"    # eligible, failed, needs_review
    review_reasons: list[str] = field(default_factory=list)
    results: list[Result] = field(default_factory=list)
    limits: dict = field(default_factory=dict)

    def exit_code(self) -> int:
        return {"eligible": 0, "failed": 1, "needs_review": 2}[self.outcome]


def limits_preexec():
    """POSIX only: applied in the child before it runs."""
    import resource

    def apply():
        resource.setrlimit(resource.RLIMIT_CPU, (CPU_LIMIT_S, CPU_LIMIT_S))
        resource.setrlimit(resource.RLIMIT_AS, (MEMORY_LIMIT_BYTES, MEMORY_LIMIT_BYTES))
        resource.setrlimit(resource.RLIMIT_FSIZE, (FILE_LIMIT_BYTES, FILE_LIMIT_BYTES))
        resource.setrlimit(resource.RLIMIT_NOFILE, (OPEN_FILES_LIMIT, OPEN_FILES_LIMIT))
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    return apply


def run_runner(runner: list[str], experiment: bytes, scene: Path, timeout: float | None = None):
    """Runs one experiment. Returns (verdict dict or None, error text, seconds)."""
    timeout = RUN_TIMEOUT_S if timeout is None else timeout
    env = {"LC_ALL": "C"}
    if os.name == "nt":
        env["SystemRoot"] = os.environ.get("SystemRoot", "C:\\Windows")
    with tempfile.TemporaryDirectory(prefix="intake-") as tmp:
        exp = Path(tmp) / "experiment.json"
        exp.write_bytes(experiment)
        cmd = runner + ["--experiment", str(exp), "--scene", str(scene)]
        started = time.monotonic()
        kwargs = {"preexec_fn": limits_preexec()} if os.name == "posix" else {}
        try:
            proc = subprocess.run(cmd, cwd=tmp, env=env, stdin=subprocess.DEVNULL, capture_output=True,
                                  timeout=timeout, **kwargs)
        except subprocess.TimeoutExpired:
            return None, f"timed out after {timeout:g} s", time.monotonic() - started
        except OSError as e:
            return None, f"the runner could not start: {e}", time.monotonic() - started
        seconds = time.monotonic() - started
    out = proc.stdout[:MAX_OUTPUT_BYTES]
    try:
        verdict = json.loads(out.decode("utf-8", "replace"))
    except ValueError:
        verdict = None
    if not isinstance(verdict, dict) or verdict.get("verdict") not in VERDICTS:
        tail = proc.stderr[-400:].decode("utf-8", "replace").strip()
        return None, f"the runner printed no verdict (exit {proc.returncode}). {tail}", seconds
    if (proc.returncode == 0) != (verdict["verdict"] == "pass"):
        return None, f'exit code {proc.returncode} disagrees with verdict "{verdict["verdict"]}"', seconds
    return verdict, "", seconds


def evaluate(changes: list[Change], base_docs: dict[str, dict], runner: list[str], scene: Path,
             runner_fn=run_runner) -> Report:
    """base_docs: path -> parsed experiment already on the base branch."""
    rep = Report(limits={
        "max_file_bytes": MAX_FILE_BYTES, "max_files": MAX_FILES, "timeout_s": RUN_TIMEOUT_S,
        "cpu_s": CPU_LIMIT_S, "memory_bytes": MEMORY_LIMIT_BYTES, "output_bytes": MAX_OUTPUT_BYTES,
    })
    if not changes:
        rep.review_reasons.append("no changed files")
    for c in changes:
        if c.status != "A":
            rep.review_reasons.append(f"{c.path}: status {c.status}; only new files are evaluated "
                                      f"(changing or removing one weakens or hides an existing check)")
        elif c.mode != "100644":
            rep.review_reasons.append(f"{c.path}: file mode {c.mode}; only regular files are evaluated "
                                      f"(a symlink or submodule can point outside the change)")
        elif not PATH.fullmatch(c.path):
            rep.review_reasons.append(f"{c.path}: outside experiments/<id>.json; code, content, workflows and "
                                      f"expected results are reviewed by a person")
    if len([c for c in changes if c.status == "A"]) > MAX_FILES:
        rep.review_reasons.append(f"more than {MAX_FILES} new experiments in one change")
    if rep.review_reasons:
        return rep

    seen_ids = {d.get("id"): p for p, d in base_docs.items()}
    seen_digest = {digest(d): p for p, d in base_docs.items()}
    any_bad = False
    for c in sorted(changes, key=lambda x: x.path):
        r = Result(path=c.path)
        rep.results.append(r)
        r.reproduce = (f"build/<preset>/hosts/headless/Release/sim_headless --experiment {c.path} "
                       f"--scene content/scenes/water_room/bundle.json")
        try:
            doc = parse_strict(c.data if c.data is not None else b"")
            check_fields(c.path, doc)
        except Rejected as e:
            r.reason = str(e)
            any_bad = True
            continue
        r.id, r.mechanism = doc["id"], doc["mechanism"]
        if r.id in seen_ids:
            r.state, r.reason = "duplicate", f'id "{r.id}" is already used by {seen_ids[r.id]}'
            any_bad = True
            continue
        d = digest(doc)
        if d in seen_digest:
            r.state = "duplicate"
            r.reason = f"measures the same thing as {seen_digest[d]} (only id, title, description or provenance differ)"
            any_bad = True
            continue
        seen_ids[r.id] = c.path
        seen_digest[d] = c.path
        verdict, err, r.seconds = runner_fn(runner, c.data, scene)
        if verdict is None:
            r.state, r.reason = "rejected", err
            any_bad = True
            continue
        r.verdict = verdict
        if verdict["verdict"] == "pass":
            r.state = "passed"
        else:
            r.state, r.reason = "failed", f'the runner says "{verdict["verdict"]}"'
            any_bad = True
    rep.outcome = "failed" if any_bad else "eligible"
    return rep


def to_json(rep: Report) -> str:
    return json.dumps({
        "outcome": rep.outcome,
        "merge": "never automatic; a person decides",
        "review_reasons": rep.review_reasons,
        "limits": rep.limits,
        "results": [r.__dict__ for r in rep.results],
    }, indent=2, sort_keys=True) + "\n"


_SAFE = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,:;/()=+-\"'%")


def md(text, limit: int = MAX_TEXT) -> str:
    """Untrusted text made safe for markdown: anything outside a small charset becomes ?, so no link,
    image, html, mention, heading, table break or code fence survives. Underscores are escaped."""
    text = str(text)
    out = []
    for ch in text[:limit]:
        out.append(ch if ch in _SAFE else "\\_" if ch == "_" else "?")
    return "".join(out) + ("..." if len(text) > limit else "")


def to_markdown(rep: Report) -> str:
    head = {
        "eligible": "All experiments passed. A reviewer can now read them; nothing merges automatically.",
        "failed": "At least one experiment did not pass. Details below.",
        "needs_review": "This change is not data-only, so no experiment was run. A reviewer decides.",
    }[rep.outcome]
    lines = ["# Experiment intake", "", head, ""]
    for reason in rep.review_reasons:
        lines.append(f"- {md(reason)}")
    if rep.results:
        lines += ["| file | state | detail |", "|---|---|---|"]
        for r in rep.results:
            detail = r.reason or (r.verdict or {}).get("verdict", "")
            lines.append(f"| {md(r.path)} | {md(r.state)} | {md(detail)} |")
        for r in rep.results:
            if r.state != "passed":
                lines += ["", f"Reproduce {md(r.path)}:", "", "    " + "".join(ch if " " <= ch <= "~" else "?" for ch in r.reproduce[:600])]
                if r.verdict:
                    lines += ["", "Runner output:", "",
                              "    " + json.dumps(r.verdict, sort_keys=True)[:2000]]
    return "\n".join(lines) + "\n"


# ---- reading the change -------------------------------------------------------------------------

def git(repo: Path, *args: str) -> bytes:
    cmd = ["git", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=", "-C", str(repo), *args]
    return subprocess.run(cmd, check=True, capture_output=True, stdin=subprocess.DEVNULL).stdout


def git_bounded(repo: Path, limit: int, *args: str) -> tuple[bytes, bool]:
    """Runs git and keeps at most `limit` bytes of stdout. Returns (bytes, truncated)."""
    cmd = ["git", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=", "-C", str(repo), *args]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL)
    data = proc.stdout.read(limit + 1)
    truncated = len(data) > limit
    if truncated:
        proc.kill()
    proc.stdout.close()
    err = proc.stderr.read()
    proc.stderr.close()
    rc = proc.wait()
    if not truncated and rc != 0:
        raise subprocess.CalledProcessError(rc, cmd, data, err)
    return data[:limit], truncated


def changes_from_git(repo: Path, base: str, head: str) -> list[Change]:
    """The raw diff of base...head (modes and blob ids), plus the head content of added experiment files
    when, and only when, the whole change is in scope. Only git objects are read; nothing is checked out.
    A listing larger than MAX_DIFF_BYTES is reported as one unreadable change."""
    raw, truncated = git_bounded(repo, MAX_DIFF_BYTES, "diff", "--raw", "--no-abbrev", "--no-renames", "-z",
                                 f"{base}...{head}")
    if truncated:
        return [Change("?", "(change listing larger than %d bytes)" % MAX_DIFF_BYTES, None)]
    parts = raw.split(b"\0")
    entries = []
    i = 0
    while i + 1 < len(parts) and parts[i].startswith(b":"):
        meta = parts[i][1:].decode("ascii", "replace").split()
        path = parts[i + 1].decode("utf-8", "replace")
        entries.append((meta[4][:1], meta[1], meta[3], path))  # status, new mode, new blob, path
        i += 2
    changes = [Change(st, path, None, mode) for st, mode, _, path in entries]
    in_scope = (0 < len(entries) <= MAX_FILES
                and all(st == "A" and mode == "100644" and PATH.fullmatch(path) for st, mode, _, path in entries))
    if in_scope:
        for c, (_, _, blob, _) in zip(changes, entries):
            size = int(git(repo, "cat-file", "-s", blob))
            c.data = git(repo, "show", blob) if size <= MAX_FILE_BYTES else b"x" * (MAX_FILE_BYTES + 1)
    return changes


def changes_from_dir(root: Path, base_paths: set[str]) -> list[Change]:
    """For a contributor's own check: every experiments/*.json not on the base is an addition."""
    out = []
    for p in sorted((root / "experiments").glob("*.json")):
        rel = f"experiments/{p.name}"
        if rel not in base_paths:
            out.append(Change("A", rel, p.read_bytes()[:MAX_FILE_BYTES + 1]))
    return out


def base_experiments(repo: Path, ref: str | None) -> dict[str, dict]:
    docs: dict[str, dict] = {}
    if ref:
        names = [n for n in git(repo, "ls-tree", "--name-only", "-z", ref, "experiments/").decode().split("\0") if n]
        reader = lambda n: git(repo, "show", f"{ref}:{n}")  # noqa: E731
    else:
        d = repo / "experiments"
        names = [f"experiments/{p.name}" for p in sorted(d.glob("*.json"))] if d.is_dir() else []
        reader = lambda n: (repo / n).read_bytes()  # noqa: E731
    for n in names:
        if not n.endswith(".json"):
            continue
        try:
            docs[n] = parse_strict(reader(n))
        except Rejected:
            continue
    return docs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", type=Path, required=True, help="the base checkout, which owns this script")
    ap.add_argument("--runner", help="sim_headless built from the base, as one command string")
    ap.add_argument("--scope-only", action="store_true",
                    help="decide only whether the change is data-only (exit 0) or needs review (exit 2); runs nothing")
    ap.add_argument("--scene", default="content/scenes/water_room/bundle.json", help="relative to --repo")
    ap.add_argument("--out", type=Path, required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--git-diff", nargs=2, metavar=("BASE", "HEAD"))
    mode.add_argument("--head-dir", type=Path)
    args = ap.parse_args()
    repo = args.repo.resolve()
    if not args.scope_only and not (repo / args.scene).is_file():
        print(f"intake: scene {args.scene} is not in the base checkout", file=sys.stderr)
        return 3
    try:
        if args.git_diff:
            base, head = args.git_diff
            changes = changes_from_git(repo, base, head)
            docs = base_experiments(repo, base)
        else:
            docs = base_experiments(repo, None)
            changes = changes_from_dir(args.head_dir.resolve(), set(docs))
        if args.scope_only:
            rep = evaluate(changes, docs, [], repo / args.scene, runner_fn=lambda *a, **k: ({"verdict": "pass"}, "", 0.0))
        elif not args.runner:
            ap.error("--runner is required unless --scope-only")
        else:
            rep = evaluate(changes, docs, shlex.split(args.runner, posix=os.name == "posix"), repo / args.scene)
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / "report.json").write_text(to_json(rep), "utf-8", newline="\n")
        (args.out / "report.md").write_text(to_markdown(rep), "utf-8", newline="\n")
    except (subprocess.CalledProcessError, OSError) as e:
        print(f"intake: evaluator failed: {e}", file=sys.stderr)
        return 3
    print(to_markdown(rep), end="")
    return rep.exit_code()


if __name__ == "__main__":
    sys.exit(main())
