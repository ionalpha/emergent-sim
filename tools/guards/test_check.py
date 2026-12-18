#!/usr/bin/env python3
"""Selftests for check.py: each rule fires on a small bad tree and stays quiet on a good one.

    python tools/guards/test_check.py
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check import Checker  # noqa: E402

GOOD = {
    "sim/include/sim/sim.h": "#include <stdint.h>\n",
    "sim/include/sim/heat.h": '#include "sim/sim.h"\n',
    "sim/include/sim/compute.h": "#include <stddef.h>\n",
    "sim/core/vec3.hpp": "#include <cmath>\nfloat len(float x) { return std::sqrt(x); }\n",
    "sim/world/world.hpp": '#include "core/vec3.hpp"\n#include "sim/sim.h"\n',
    "sim/systems/heat/system.cmake": "sim_system(NAME heat PHASE 100 SOURCES heat.cpp TESTS tests/t.cpp OWNS heat_field)\n",
    "sim/systems/heat/README.md": "# heat\n\n- **Multiplayer:** state only.\n",
    "sim/systems/heat/heat.hpp": '#include "world/world.hpp"\n',
    "sim/systems/heat/heat.cpp": '#include "heat.hpp"\n#include <vector>\n',
    "sim/systems/heat/tests/t.cpp": '#include "sim/heat.h"\n#include "support/world.hpp"\n#include <doctest/doctest.h>\n',
    "sim/systems/rigid_bodies/system.cmake":
        "sim_system(NAME rigid_bodies PHASE 200 SOURCES a.cpp LINK Jolt TESTS tests/t.cpp OWNS rigid_poses)\n",
    "sim/systems/rigid_bodies/README.md": "# rigid_bodies\n\n- **Multiplayer:** state only.\n",
    "sim/systems/rigid_bodies/a.cpp": "#include <Jolt/Jolt.h>\n",
    "sim/systems/rigid_bodies/tests/t.cpp": '#include "sim/sim.h"\n',
    "sim/scene/scene.hpp": '#include "core/vec3.hpp"\n#include "sim/sim.h"\n',
    "sim/gen/structure/README.md": "# structure\n",
    "sim/gen/structure/structure.cpp": '#include "scene/scene.hpp"\n#include "structure.hpp"\n',
    "sim/gen/structure/structure.hpp": '#include "core/vec3.hpp"\n',
    "sim/gen/structure/tests/t.cpp": '#include "support/world.hpp"\n#include <doctest/doctest.h>\n',
    ".gitattributes": "* text=auto eol=lf\n*.png filter=lfs diff=lfs merge=lfs -text\n",
    "content/README.md": "# content\n",
    "content/props/doors/door_wood/prop.json": '{"id": "door_wood"}\n',
    "content/props/doors/door_wood/albedo.png": "png\n",
    "content/props/doors/door_wood/SOURCE.md": "Made for this project. MIT.\n",
    "content/themes/retro.json": '{"id": "retro", "extends": "industrial"}\n',
    "hosts/godot/src/room.cpp": '#include "sim/sim.h"\n#include <godot_cpp/godot.hpp>\n',
    "hosts/headless/main.cpp": '#include "sim/sim.h"\n#include <cstdio>\n',
    "tests/world/w.cpp": '#include "sim/sim.h"\n#include "support/world.hpp"\n',
}


class GuardTests(unittest.TestCase):
    def run_tree(self, overrides: dict[str, str | None] | None = None) -> list[str]:
        files = dict(GOOD)
        for k, v in (overrides or {}).items():
            if v is None:
                files.pop(k, None)
            else:
                files[k] = v
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for rel, text in files.items():
                p = root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(text.encode("utf-8"))
            return Checker(root).run()

    def assertRule(self, problems: list[str], rule: str, where: str) -> None:
        hits = [p for p in problems if f"[{rule}]" in p and where in p]
        self.assertTrue(hits, f"expected [{rule}] at {where}, got {problems}")

    def test_good_tree_is_clean(self):
        self.assertEqual(self.run_tree(), [])

    def test_engine_header_in_sim(self):
        problems = self.run_tree({"sim/world/world.hpp": "#include <godot_cpp/godot.hpp>\n"})
        self.assertRule(problems, "engine-free", "sim/world/world.hpp:1")

    def test_library_outside_its_system(self):
        problems = self.run_tree({"sim/systems/heat/heat.cpp": "#include <Jolt/Jolt.h>\n"})
        self.assertRule(problems, "engine-free", "sim/systems/heat/heat.cpp:1")

    def test_public_header_must_be_c(self):
        problems = self.run_tree({"sim/include/sim/heat.h": "#include <vector>\n"})
        self.assertRule(problems, "layers", "sim/include/sim/heat.h:1")

    def test_core_cannot_reach_world(self):
        problems = self.run_tree({"sim/core/vec3.hpp": '#include "world/world.hpp"\n'})
        self.assertRule(problems, "layers", "sim/core/vec3.hpp:1")

    def test_system_cannot_include_another(self):
        for target in ("../rigid_bodies/a.cpp", "systems/rigid_bodies/a.cpp"):
            problems = self.run_tree({"sim/systems/heat/heat.cpp": f'#include "{target}"\n'})
            self.assertRule(problems, "no-cross-system", "sim/systems/heat/heat.cpp:1")

    def test_system_cannot_include_missing_local(self):
        problems = self.run_tree({"sim/systems/heat/heat.cpp": '#include "a.cpp"\n'})
        self.assertRule(problems, "layers", "sim/systems/heat/heat.cpp:1")

    def test_hosts_use_public_api_only(self):
        problems = self.run_tree({"hosts/godot/src/room.cpp": '#include "world/world.hpp"\n'})
        self.assertRule(problems, "hosts-public", "hosts/godot/src/room.cpp:1")

    def test_headless_has_no_engine(self):
        problems = self.run_tree({"hosts/headless/main.cpp": "#include <godot_cpp/godot.hpp>\n"})
        self.assertRule(problems, "engine-free", "hosts/headless/main.cpp:1")

    def test_file_reading_is_the_hosts_job(self):
        include = "#include <filesystem>\n#include <fstream>\n"
        self.assertEqual(self.run_tree({"hosts/headless/main.cpp": include}), [])
        self.assertRule(self.run_tree({"sim/systems/heat/heat.cpp": include}), "engine-free",
                        "sim/systems/heat/heat.cpp:1")

    def test_determinism_bans(self):
        for code in ("int r = rand();", "auto t = std::chrono::steady_clock::now();",
                     "std::unordered_map<int, int> m;", "float s = std::sin(x);", "float p = powf(a, b);",
                     "float f = std::fma(a, b, c);", "long double d;"):
            problems = self.run_tree({"sim/systems/heat/heat.cpp": code + "\n"})
            self.assertRule(problems, "determinism", "sim/systems/heat/heat.cpp:1")

    def test_determinism_ignores_comments_and_tests(self):
        problems = self.run_tree({
            "sim/systems/heat/heat.cpp": "// unlike sin(x), this is exact\n",
            "sim/systems/heat/tests/t.cpp": "float s = std::sin(1.0f);\n",
        })
        self.assertEqual(problems, [])

    def test_allow_needs_rule_and_reason(self):
        ok = self.run_tree({"sim/systems/heat/heat.cpp": "int r = rand(); // guard: allow determinism (seed only)\n"})
        self.assertEqual(ok, [])
        bare = self.run_tree({"sim/systems/heat/heat.cpp": "int r = rand(); // guard: allow determinism\n"})
        self.assertRule(bare, "determinism", "heat.cpp:1")
        wrong = self.run_tree({"sim/systems/heat/heat.cpp": "int r = rand(); // guard: allow layers (no)\n"})
        self.assertRule(wrong, "determinism", "heat.cpp:1")

    def test_system_layout(self):
        self.assertRule(self.run_tree({"sim/systems/heat/README.md": None}), "system-layout", "sim/systems/heat")
        self.assertRule(self.run_tree({"sim/systems/heat/tests/t.cpp": None}), "system-layout", "sim/systems/heat")
        self.assertRule(self.run_tree({"sim/systems/heat/include/sim/heat.h": "\n"}), "system-layout",
                        "sim/systems/heat")
        self.assertRule(self.run_tree({"sim/include/sim/stray.h": "\n"}), "system-layout", "stray.h")
        # scene.h is the loader's public header, the one header that is neither a system's nor sim.h.
        self.assertEqual(self.run_tree({"sim/include/sim/scene.h": "\n"}), [])

    def test_deferred_work(self):
        problems = self.run_tree({"hosts/headless/main.cpp": "// TODO: later\n"})
        self.assertRule(problems, "deferred-work", "hosts/headless/main.cpp:1")

    def test_whitespace(self):
        self.assertRule(self.run_tree({"sim/core/vec3.hpp": "int x;\r\n"}), "whitespace", "vec3.hpp")
        self.assertRule(self.run_tree({"sim/core/vec3.hpp": "int x;"}), "whitespace", "vec3.hpp")
        self.assertRule(self.run_tree({"sim/core/vec3.hpp": "int x; \n"}), "whitespace", "vec3.hpp:1")
        self.assertRule(self.run_tree({"sim/core/vec3.hpp": "\tint x;\n"}), "whitespace", "vec3.hpp:1")

    def test_generator_layers(self):
        for target in ("world/world.hpp", "systems/heat/heat.hpp", "gen/terrain/t.hpp"):
            problems = self.run_tree({"sim/gen/structure/structure.cpp": f'#include "{target}"\n'})
            self.assertTrue(any("structure.cpp:1" in p for p in problems), f"{target}: {problems}")
        problems = self.run_tree({"sim/systems/heat/heat.cpp": '#include "gen/structure/structure.hpp"\n'})
        self.assertRule(problems, "no-cross-system", "sim/systems/heat/heat.cpp:1")
        problems = self.run_tree({"sim/scene/scene.hpp": '#include "world/world.hpp"\n'})
        self.assertRule(problems, "layers", "sim/scene/scene.hpp:1")
        problems = self.run_tree({"hosts/headless/main.cpp": '#include "scene/scene.hpp"\n'})
        self.assertRule(problems, "hosts-public", "hosts/headless/main.cpp:1")

    def test_generator_layout(self):
        self.assertRule(self.run_tree({"sim/gen/structure/README.md": None}), "system-layout", "sim/gen/structure")
        self.assertRule(self.run_tree({"sim/gen/structure/tests/t.cpp": None}), "system-layout",
                        "sim/gen/structure")

    def test_content_ids(self):
        missing = self.run_tree({"content/themes/retro.json": '{"extends": "industrial"}\n'})
        self.assertRule(missing, "content-id", "content/themes/retro.json")
        bad = self.run_tree({"content/themes/retro.json": '{"id": "themes/Retro"}\n'})
        self.assertRule(bad, "content-id", "content/themes/retro.json")
        duplicate = self.run_tree({"content/themes/retro.json": '{"id": "door_wood"}\n'})
        self.assertRule(duplicate, "content-id", "content/themes/retro.json")
        broken = self.run_tree({"content/themes/retro.json": '{"id": \n'})
        self.assertRule(broken, "content-id", "content/themes/retro.json")

    def test_content_binaries(self):
        no_lfs = self.run_tree({"content/props/doors/door_wood/mesh.glb": "glb\n"})
        self.assertRule(no_lfs, "content-files", "mesh.glb")
        no_source = self.run_tree({"content/props/doors/door_wood/SOURCE.md": None})
        self.assertRule(no_source, "content-files", "albedo.png")

    # ---- system contracts ---------------------------------------------------------------------

    @staticmethod
    def system(name: str, phase: int, extra: str = "") -> dict[str, str]:
        d = f"sim/systems/{name}"
        return {
            f"{d}/system.cmake": f"sim_system(NAME {name} PHASE {phase} SOURCES a.cpp TESTS tests/t.cpp {extra})\n",
            f"{d}/README.md": f"# {name}\n\n- **Multiplayer:** state only.\n",
            f"{d}/a.cpp": "int x;\n",
            f"{d}/tests/t.cpp": '#include "sim/sim.h"\n',
        }

    def contract_tree(self, heat: str = "OWNS heat_field", chars: str = "EMITS pushes",
                      rigid: str = "CONSUMES pushes", extra: dict[str, str] | None = None) -> list[str]:
        files: dict[str, str | None] = {}
        files.update(self.system("heat", 100, heat))
        files.update(self.system("characters", 150, chars))
        files.update(self.system("rigid_bodies", 200, rigid))
        files["sim/systems/rigid_bodies/a.cpp"] = "#include <Jolt/Jolt.h>\n"
        files["sim/systems/rigid_bodies/system.cmake"] = (
            f"sim_system(NAME rigid_bodies PHASE 200 SOURCES a.cpp LINK Jolt TESTS tests/t.cpp {rigid})\n")
        files.update(extra or {})
        return self.run_tree(files)

    def test_contracts_good_tree(self):
        self.assertEqual(self.contract_tree(), [])

    def test_contracts_link_not_swallowing_keywords(self):
        # Jolt stays rigid_bodies' only library even with contract keywords after LINK, and
        # LINK followed by contract keywords is still read as a library list.
        files = {"sim/systems/rigid_bodies/system.cmake":
                 "sim_system(NAME rigid_bodies PHASE 200 SOURCES a.cpp LINK Jolt CONSUMES pushes TESTS tests/t.cpp)\n"}
        self.assertEqual(self.contract_tree(rigid="", extra=files), [])
        files["sim/systems/rigid_bodies/a.cpp"] = "#include <Other/x.h>\n"
        self.assertRule(self.contract_tree(extra=files), "engine-free", "rigid_bodies/a.cpp:1")

    def test_contracts_unique_writer(self):
        problems = self.contract_tree(chars="EMITS pushes OWNS heat_field")
        self.assertRule(problems, "contracts", "sim/systems/characters/system.cmake")
        self.assertTrue(any("heat_field" in p and "heat" in p for p in problems), problems)

    def test_contracts_push_after_consumer(self):
        # A system after phase 200 emitting pushes: the world clears them unread.
        problems = self.contract_tree(extra=self.system("moisture", 250, "EMITS pushes"))
        self.assertRule(problems, "contracts", "sim/systems/moisture/system.cmake")
        self.assertTrue(any("pushes" in p and "200" in p for p in problems), problems)

    def test_contracts_push_same_phase(self):
        problems = self.contract_tree(extra=self.system("moisture", 200, "EMITS pushes"))
        self.assertRule(problems, "contracts", "moisture/system.cmake")

    def test_contracts_push_before_consumer_is_fine(self):
        self.assertEqual(self.contract_tree(extra=self.system("moisture", 120, "EMITS pushes")), [])

    def test_contracts_missing_provider(self):
        problems = self.contract_tree(extra=self.system("moisture", 120, "READS heat_field_typo"))
        self.assertRule(problems, "contracts", "moisture/system.cmake")
        self.assertRule(self.contract_tree(rigid="CONSUMES nothing_emits_this"), "contracts",
                        "rigid_bodies/system.cmake")

    def test_contracts_emission_nobody_consumes(self):
        self.assertRule(self.contract_tree(rigid=""), "contracts", "characters/system.cmake")

    def test_contracts_live_read_needs_earlier_owner(self):
        problems = self.contract_tree(extra=self.system("moisture", 50, "READS heat_field"))
        self.assertRule(problems, "contracts", "moisture/system.cmake")
        self.assertTrue(any("SNAPSHOTS" in p for p in problems), problems)
        self.assertEqual(self.contract_tree(extra=self.system("moisture", 120, "READS heat_field")), [])

    def test_contracts_snapshot_read_any_phase(self):
        extra = self.system("moisture", 50, "READS heat_field")
        self.assertEqual(self.contract_tree(heat="OWNS heat_field SNAPSHOTS heat_field", extra=extra), [])

    def test_contracts_snapshot_needs_ownership(self):
        self.assertRule(self.contract_tree(heat="SNAPSHOTS heat_field"), "contracts", "heat/system.cmake")

    def test_contracts_cannot_read_own(self):
        self.assertRule(self.contract_tree(heat="OWNS heat_field READS heat_field"), "contracts", "heat/system.cmake")

    def test_contracts_after(self):
        missing = self.contract_tree(extra=self.system("moisture", 120, "AFTER no_such_system"))
        self.assertRule(missing, "contracts", "moisture/system.cmake")
        early = self.contract_tree(extra=self.system("moisture", 90, "AFTER heat"))
        self.assertRule(early, "contracts", "moisture/system.cmake")
        self.assertEqual(self.contract_tree(extra=self.system("moisture", 120, "AFTER heat")), [])

    def test_contracts_cycle(self):
        files = {}
        files.update(self.system("alpha", 300, "AFTER beta"))
        files.update(self.system("beta", 300, "AFTER alpha"))
        cyc = [p for p in self.contract_tree(extra=files) if "cycle" in p]
        self.assertTrue(cyc and "alpha" in cyc[0] and "beta" in cyc[0], cyc)

    def test_contracts_cycle_through_resources(self):
        files = {}
        files.update(self.system("alpha", 300, "OWNS ra READS rb"))
        files.update(self.system("beta", 400, "OWNS rb READS ra"))
        self.assertTrue(any("cycle" in p for p in self.contract_tree(extra=files)))
        snap = {}
        snap.update(self.system("alpha", 300, "OWNS ra READS rb"))
        snap.update(self.system("beta", 400, "OWNS rb SNAPSHOTS rb READS ra"))
        self.assertEqual(self.contract_tree(extra=snap), [])

    def test_contracts_aspect_has_one_owner(self):
        self.assertEqual(self.contract_tree(heat="OWNS heat_field ASPECTS body"), [])
        files = self.system("moisture", 250, "AFTER heat ASPECTS body")
        problems = self.contract_tree(heat="OWNS heat_field ASPECTS body", extra=files)
        self.assertRule(problems, "contracts", "moisture/system.cmake")
        self.assertRule(problems, "contracts", "heat/system.cmake")

    def test_contracts_aspect_names(self):
        self.assertRule(self.contract_tree(heat="OWNS heat_field ASPECTS Bad-Name"), "contracts", "heat/system.cmake")

    def test_contracts_syntax(self):
        for bad in ("OWNS Heat-Field", "OWNS heat_field BOGUS x", "OWNS heat_field OWNS heat_field", "OWNS"):
            self.assertRule(self.contract_tree(heat=bad), "contracts", "heat/system.cmake")

    def test_contracts_every_system_declares_something(self):
        # A system with no contract keyword is invisible to the graph; say so rather than pass it.
        problems = self.contract_tree(extra=self.system("moisture", 120))
        self.assertRule(problems, "contracts", "moisture/system.cmake")
        self.assertTrue(any("declares no contract" in p for p in problems), problems)

    def test_contracts_comments_ignored(self):
        files = self.system("moisture", 120)
        files["sim/systems/moisture/system.cmake"] = (
            "sim_system(NAME moisture PHASE 120 SOURCES a.cpp # OWNS heat_field\n OWNS moisture_field TESTS tests/t.cpp)\n")
        self.assertEqual(self.contract_tree(extra=files), [])

    def test_system_readme_covers_multiplayer(self):
        for text in ("# heat\n", "# heat\n\n- **Multiplayer:**\n", "# heat\n\nMultiplayer: later.\n"):
            problems = self.run_tree({"sim/systems/heat/README.md": text})
            self.assertRule(problems, "system-layout", "sim/systems/heat/README.md")

    def test_build_output_is_skipped(self):
        problems = self.run_tree({"build/gen/x.cpp": "#include <godot_cpp/godot.hpp>\n// TODO\n"})
        self.assertEqual(problems, [])


if __name__ == "__main__":
    unittest.main()
