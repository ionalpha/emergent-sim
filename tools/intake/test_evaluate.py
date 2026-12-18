#!/usr/bin/env python3
"""Selftests for evaluate.py, with fake runners (small Python scripts) standing in for sim_headless.

    python tools/intake/test_evaluate.py
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import evaluate as ev  # noqa: E402

PROV = {"author": "someone", "source": "original", "license": "MIT"}


def exp(ident="towel_wipe", mechanism="moisture_transfer", **extra) -> bytes:
    doc = {"id": ident, "mechanism": mechanism, "provenance": PROV, "steps": 10}
    doc.update(extra)
    return json.dumps(doc).encode()


def added(ident="towel_wipe", data: bytes | None = None) -> ev.Change:
    return ev.Change("A", f"experiments/{ident}.json", exp(ident) if data is None else data)


def fake_runner(tmp: Path, body: str) -> list[str]:
    script = tmp / "runner.py"
    script.write_text(body, encoding="utf-8")
    return [sys.executable, "-I", str(script)]


PASSING = ('import json,sys\nprint(json.dumps({"verdict":"pass"}))\n')
FAILING = ('import json,sys\nprint(json.dumps({"verdict":"fail","assertion":"wet_after"}))\nsys.exit(1)\n')


class IntakeTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        self.scene = self.tmp / "scene.json"
        self.scene.write_text("{}", encoding="utf-8")

    def tearDown(self):
        self._tmp.cleanup()

    def run_eval(self, changes, base=None, body=PASSING, runner_fn=ev.run_runner):
        return ev.evaluate(changes, base or {}, fake_runner(self.tmp, body), self.scene, runner_fn)

    # ---- scope ----

    def test_new_experiment_passes_and_is_only_eligible(self):
        rep = self.run_eval([added()])
        self.assertEqual((rep.outcome, rep.exit_code(), rep.results[0].state), ("eligible", 0, "passed"))
        self.assertIn("never automatic", ev.to_json(rep))
        self.assertIn("nothing merges automatically", ev.to_markdown(rep))

    def test_anything_else_goes_to_review_and_is_not_run(self):
        calls = []

        def spy(*a, **k):
            calls.append(a)
            return {"verdict": "pass"}, "", 0.0

        for change in (ev.Change("M", "experiments/room.json", b"{}"),
                       ev.Change("D", "experiments/room.json", None),
                       ev.Change("A", "sim/world/world.cpp", b"int x;"),
                       ev.Change("A", ".github/workflows/ci.yml", b"on: push"),
                       ev.Change("A", "experiments/sub/x.json", b"{}"),
                       ev.Change("A", "experiments/Bad-Name.json", b"{}")):
            rep = self.run_eval([added(), change], runner_fn=spy)
            self.assertEqual((rep.outcome, rep.exit_code()), ("needs_review", 2), change.path)
        self.assertEqual(calls, [])

    def test_empty_change_needs_review(self):
        self.assertEqual(self.run_eval([]).outcome, "needs_review")

    def test_too_many_files(self):
        rep = self.run_eval([added(f"e{i}") for i in range(ev.MAX_FILES + 1)])
        self.assertEqual(rep.outcome, "needs_review")

    # ---- validity ----

    def test_invalid_json_and_fields_are_rejected_with_reasons(self):
        cases = {
            "duplicate key": b'{"id":"x","id":"x"}',
            "not valid JSON": b"{",
            "NaN": b'{"id":"x","v":NaN}',
            "top level": b"[]",
            "deeper": b'{"id":"x","a":' + b"[" * 50 + b"]" * 50 + b"}",
            "bytes": b'{"id":"x","pad":"' + b"a" * (ev.MAX_FILE_BYTES + 1) + b'"}',
            "mechanism": json.dumps({"id": "x", "provenance": PROV}).encode(),
            "provenance": json.dumps({"id": "x", "mechanism": "m"}).encode(),
            "license": json.dumps({"id": "x", "mechanism": "m", "provenance": {**PROV, "license": "GPL-3.0"}}).encode(),
            "author": json.dumps({"id": "x", "mechanism": "m", "provenance": {**PROV, "author": " "}}).encode(),
            "file name": json.dumps({"id": "other", "mechanism": "m", "provenance": PROV}).encode(),
        }
        for needle, data in cases.items():
            rep = self.run_eval([ev.Change("A", "experiments/x.json", data)])
            self.assertEqual((rep.outcome, rep.results[0].state), ("failed", "rejected"), needle)
            self.assertIn(needle, rep.results[0].reason, needle)

    # ---- duplicates ----

    def test_duplicate_id_against_base(self):
        base = {"experiments/towel_wipe.json": json.loads(exp("towel_wipe", steps=99))}
        rep = self.run_eval([added()], base=base)
        self.assertEqual(rep.results[0].state, "duplicate")

    def test_duplicate_content_under_new_id_and_title(self):
        base = {"experiments/room.json": json.loads(exp("room", title="Old"))}
        rep = self.run_eval([added("renamed", exp("renamed", title="New"))], base=base)
        self.assertEqual(rep.results[0].state, "duplicate")
        self.assertIn("room.json", rep.results[0].reason)

    def test_duplicate_within_the_change(self):
        rep = self.run_eval([added("a"), added("b")])
        self.assertEqual([r.state for r in rep.results], ["passed", "duplicate"])

    def test_different_content_same_mechanism_is_allowed(self):
        rep = self.run_eval([added("a"), ev.Change("A", "experiments/b.json", exp("b", steps=11))])
        self.assertEqual(rep.outcome, "eligible")

    # ---- the runner ----

    def test_failing_runner_fails_with_reproduction(self):
        rep = self.run_eval([added()], body=FAILING)
        self.assertEqual((rep.outcome, rep.exit_code(), rep.results[0].state), ("failed", 1, "failed"))
        md = ev.to_markdown(rep)
        self.assertIn("sim_headless --experiment experiments/towel_wipe.json", md)
        self.assertIn("wet_after", md)

    def test_runner_without_verdict_or_disagreeing_exit(self):
        for body in ("print('hello')\n", "import sys\nprint('{}')\n",
                     'import json,sys\nprint(json.dumps({"verdict":"pass"}))\nsys.exit(3)\n',
                     'import json,sys\nprint(json.dumps({"verdict":"fail"}))\n'):
            rep = self.run_eval([added()], body=body)
            self.assertEqual(rep.results[0].state, "rejected", body)

    def test_runner_timeout(self):
        verdict, err, _ = ev.run_runner(fake_runner(self.tmp, "import time\ntime.sleep(30)\n"), exp(), self.scene,
                                        timeout=1)
        self.assertIsNone(verdict)
        self.assertIn("timed out", err)

    def test_timeout_through_evaluate_is_a_failure_not_a_pass(self):
        old = ev.RUN_TIMEOUT_S
        ev.RUN_TIMEOUT_S = 1
        try:
            rep = self.run_eval([added()], body="import time\ntime.sleep(30)\n")
        finally:
            ev.RUN_TIMEOUT_S = old
        self.assertEqual((rep.outcome, rep.exit_code(), rep.results[0].state), ("failed", 1, "rejected"))
        self.assertIn("timed out", rep.results[0].reason)

    def test_runner_reports_wrong_references_as_invalid(self):
        # The runner owns reference checks (unknown material, scene, object id); its verdict must fail the change.
        for name, code in (("invalid", 2), ("unsupported", 3), ("error", 4)):
            body = ('import json,sys\nprint(json.dumps({"verdict":"%s","path":"objects[0].material",'
                    '"message":"unknown material id"}))\nsys.exit(%d)\n' % (name, code))
            rep = self.run_eval([added()], body=body)
            self.assertEqual((rep.outcome, rep.results[0].state), ("failed", "failed"), name)
            self.assertIn("unknown material id", ev.to_markdown(rep))

    def test_missing_scene_is_an_evaluator_failure(self):
        cp = subprocess.run([sys.executable, "-I", str(Path(ev.__file__)), "--repo", str(self.tmp), "--runner", "x",
                             "--head-dir", str(self.tmp), "--out", str(self.tmp / "o"),
                             "--scene", "content/scenes/none/scene.json"], capture_output=True)
        self.assertEqual(cp.returncode, 3)

    @unittest.skipUnless(os.environ.get("SIM_HEADLESS"), "set SIM_HEADLESS to the built sim_headless to run this")
    def test_real_runner_integration(self):
        # Needs the headless host's --experiment mode. A malformed file must come back invalid, not pass.
        repo = Path(__file__).resolve().parents[2]
        scene = repo / "content" / "scenes" / "room" / "scene.json"
        runner = [os.environ["SIM_HEADLESS"]]
        verdict, err, _ = ev.run_runner(runner, b'{"id": "x", "steps": -1}', scene)
        self.assertEqual(err, "")
        self.assertEqual(verdict["verdict"], "invalid")
        room = repo / "experiments" / "room.json"
        if room.is_file():
            verdict, err, _ = ev.run_runner(runner, room.read_bytes(), scene)
            self.assertEqual((err, verdict["verdict"]), ("", "pass"))

    def test_runner_output_is_capped_and_env_is_scrubbed(self):
        body = ("import os,json,sys\nsys.stdout.write(' ' * 2000000)\n"
                "print(json.dumps({'verdict':'pass','env':sorted(os.environ)}))\n")
        verdict, err, _ = ev.run_runner(fake_runner(self.tmp, body), exp(), self.scene)
        self.assertIsNone(verdict, "the verdict lies past the output cap")
        body = ("import os,json\nprint(json.dumps({'verdict':'pass','env':sorted(os.environ),"
                "'cwd':os.getcwd(),'args':__import__('sys').argv[1:]}))\n")
        verdict, err, _ = ev.run_runner(fake_runner(self.tmp, body), exp(), self.scene)
        self.assertEqual(err, "")
        self.assertNotIn("PATH", verdict["env"])
        self.assertNotIn("GITHUB_TOKEN", verdict["env"])
        self.assertEqual(verdict["args"][0], "--experiment")
        self.assertNotEqual(Path(verdict["cwd"]), Path.cwd())

    # ---- reports ----

    def test_reports_are_readable_and_machine_checkable(self):
        rep = self.run_eval([added(), ev.Change("A", "experiments/bad.json", b"{")])
        data = json.loads(ev.to_json(rep))
        self.assertEqual(data["outcome"], "failed")
        self.assertEqual({r["path"]: r["state"] for r in data["results"]},
                         {"experiments/bad.json": "rejected", "experiments/towel_wipe.json": "passed"})
        self.assertIn("| experiments/bad.json | rejected |", ev.to_markdown(rep))

    # ---- git mode: the head is read from objects, never checked out ----

    def test_git_diff_reads_head_objects(self):
        repo = self.tmp / "repo"
        repo.mkdir()

        def g(*a):
            subprocess.run(["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", *a],
                           check=True, capture_output=True)

        g("init", "-q", "-b", "main")
        (repo / "experiments").mkdir()
        (repo / "experiments" / "room.json").write_bytes(exp("room"))
        g("add", "."), g("commit", "-qm", "base")
        base = subprocess.run(["git", "-C", str(repo), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
        g("checkout", "-q", "-b", "pr")
        (repo / "experiments" / "towel_wipe.json").write_bytes(exp("towel_wipe", steps=3))
        (repo / "experiments" / "room.json").write_bytes(exp("room", steps=5))
        g("add", "."), g("commit", "-qm", "pr")
        changes = ev.changes_from_git(repo, base, "pr")
        self.assertEqual({(c.status, c.path) for c in changes},
                         {("A", "experiments/towel_wipe.json"), ("M", "experiments/room.json")})
        self.assertEqual(self.run_eval(changes).outcome, "needs_review")
        self.assertTrue(all(c.data is None for c in changes), "an out-of-scope change reads no blobs")
        docs = ev.base_experiments(repo, base)
        self.assertEqual(list(docs), ["experiments/room.json"])
        g("checkout", "-q", "-b", "pr2", base)
        (repo / "experiments" / "towel_wipe.json").write_bytes(exp("towel_wipe", steps=3))
        g("add", "."), g("commit", "-qm", "pr2")
        changes = ev.changes_from_git(repo, base, "pr2")
        self.assertEqual([(c.status, c.path, c.mode) for c in changes],
                         [("A", "experiments/towel_wipe.json", "100644")])
        self.assertEqual(self.run_eval(changes, base=docs).outcome, "eligible")

    def make_pr(self, name, files: dict[str, bytes], modes: dict[str, str] | None = None):
        """A repo with one base commit and a branch `pr` that adds `files`. modes maps a path to a git mode."""
        repo = self.tmp / name
        repo.mkdir()

        def g(*a, inp=None):
            return subprocess.run(["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", *a],
                                  check=True, capture_output=True, input=inp).stdout

        g("init", "-q", "-b", "main")
        (repo / "README.md").write_text("x\n")
        g("add", "."), g("commit", "-qm", "base")
        base = g("rev-parse", "HEAD").decode().strip()
        for path, data in files.items():
            sha = g("hash-object", "-w", "--stdin", inp=data).decode().strip()
            g("update-index", "--add", "--cacheinfo", f"{(modes or {}).get(path, '100644')},{sha},{path}")
        g("commit", "-qm", "pr")
        head = g("rev-parse", "HEAD").decode().strip()
        return repo, base, head

    def spy_git(self):
        calls = []
        real = ev.git

        def spy(repo, *a):
            calls.append(a)
            return real(repo, *a)
        return calls, spy

    def test_git_blobs_are_not_read_when_the_change_is_out_of_scope(self):
        files = {f"experiments/e{i}.json": exp(f"e{i}") for i in range(ev.MAX_FILES + 1)}
        repo, base, head = self.make_pr("many", files)
        calls, spy = self.spy_git()
        ev.git, real = spy, ev.git
        try:
            changes = ev.changes_from_git(repo, base, head)
        finally:
            ev.git = real
        self.assertEqual(len(changes), ev.MAX_FILES + 1)
        self.assertEqual([c for c in calls if c[0] in ("show", "cat-file")], [])
        self.assertEqual(self.run_eval(changes).outcome, "needs_review")
        # Same for a change that also touches code: nothing is read.
        repo, base, head = self.make_pr("mixed", {"experiments/a.json": exp("a"), "src.cpp": b"int x;\n"})
        calls, spy = self.spy_git()
        ev.git, real = spy, ev.git
        try:
            ev.changes_from_git(repo, base, head)
        finally:
            ev.git = real
        self.assertEqual([c for c in calls if c[0] in ("show", "cat-file")], [])

    def test_git_oversize_blob_is_not_read(self):
        big = b"{" + b" " * (ev.MAX_FILE_BYTES + 10) + b"}"
        repo, base, head = self.make_pr("big", {"experiments/big.json": big})
        calls, spy = self.spy_git()
        ev.git, real = spy, ev.git
        try:
            changes = ev.changes_from_git(repo, base, head)
        finally:
            ev.git = real
        self.assertEqual([c for c in calls if c[0] == "show"], [])
        rep = self.run_eval(changes)
        self.assertEqual(rep.outcome, "failed")
        self.assertIn("the limit is", rep.results[0].reason)

    def test_symlinks_and_other_modes_need_review(self):
        for mode in ("120000", "160000", "100755"):
            files = {"experiments/link.json": b"experiments/room.json"}
            if mode == "160000":
                files = {"experiments/link.json": b""}
            repo, base, head = self.make_pr(f"mode{mode}", files, {"experiments/link.json": mode})
            if mode == "160000":
                continue  # a gitlink needs an existing commit object; the raw mode check is covered by Change below
            changes = ev.changes_from_git(repo, base, head)
            self.assertEqual(changes[0].mode, mode)
            rep = self.run_eval(changes)
            self.assertEqual(rep.outcome, "needs_review", mode)
            self.assertTrue(any("mode" in r for r in rep.review_reasons), rep.review_reasons)
        self.assertEqual(self.run_eval([ev.Change("A", "experiments/a.json", exp("a"), mode="160000")]).outcome,
                         "needs_review")

    def test_git_diff_is_bounded(self):
        repo, base, head = self.make_pr("wide", {f"experiments/e{i}.json": b"{}" for i in range(20)})
        old = ev.MAX_DIFF_BYTES
        ev.MAX_DIFF_BYTES = 200
        try:
            changes = ev.changes_from_git(repo, base, head)
        finally:
            ev.MAX_DIFF_BYTES = old
        self.assertEqual(self.run_eval(changes).outcome, "needs_review")

    def test_markdown_escapes_untrusted_text(self):
        evil = "experiments/x`<img src=x onerror=1>[a](http://e)@octocat|\n# h.json"
        rep = self.run_eval([ev.Change("M", evil, None), ev.Change("A", "experiments/a.json", b"{")])
        md = ev.to_markdown(rep)
        for bad in ("`<", "<img", "](http", "@octocat", "\n# h", "onerror=1>"):
            self.assertNotIn(bad, md)
        rep = self.run_eval([ev.Change("A", "experiments/a.json", exp("a", mechanism="@octocat <b>x</b> [l](u)"))])
        md = ev.to_markdown(rep)
        for bad in ("@octocat", "<b>", "[l](u)"):
            self.assertNotIn(bad, md)
        self.assertEqual(ev.md("a_b @c <d> `e` | f\ng"), "a\\_b ?c ?d? ?e? ? f?g")

    def test_scope_only_runs_nothing(self):
        repo = self.tmp / "repo2"
        repo.mkdir()
        g = lambda *a: subprocess.run(["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", *a],  # noqa: E731
                                      check=True, capture_output=True)
        g("init", "-q", "-b", "main")
        (repo / "README.md").write_text("x\n")
        g("add", "."), g("commit", "-qm", "base")
        g("checkout", "-q", "-b", "pr")
        (repo / "experiments").mkdir()
        (repo / "experiments" / "a.json").write_bytes(exp("a"))
        g("add", "."), g("commit", "-qm", "data")
        script = str(Path(ev.__file__))
        run = lambda: subprocess.run([sys.executable, "-I", script, "--repo", str(repo), "--scope-only",  # noqa: E731
                                      "--git-diff", "main", "pr", "--out", str(self.tmp / "o")], capture_output=True)
        self.assertEqual(run().returncode, 0)
        (repo / "evil.cpp").write_text("int x;\n")
        g("add", "."), g("commit", "-qm", "code")
        self.assertEqual(run().returncode, 2)


if __name__ == "__main__":
    unittest.main()
