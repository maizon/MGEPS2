#!/usr/bin/env python3
"""Testes host do tools/city_editor.py (so stdlib).

Cobre determinismo (mesma seed/config = mesmos bytes de chunk e de
manifesto), parametros invalidos, exportacao (chunks + manifesto,
so manifesto, so chunks, --forcar), semantica do mapa (predio fora
de rua, altura respeitada, densidade 0/1 e monotonica) e validacao
dos .mgck gerados pelo tools/chunk_tool.py (parse, checksum FNV-1a,
--check e --budget em subprocesso).

Uso: python3 tests/test_city_editor.py
"""

import hashlib
import importlib.util
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.dont_write_bytecode = True  # nao gerar __pycache__ nos testes

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "city_editor.py"
CHUNK_TOOL = ROOT / "tools" / "chunk_tool.py"


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


city_editor = load_module("city_editor", TOOL)
chunk_tool = load_module("chunk_tool_ref", CHUNK_TOOL)
CityConfig = city_editor.CityConfig

BASE = dict(seed=7, width_m=128.0, depth_m=96.0, density=0.65,
            max_height_m=36.0, street_spacing_m=32.0,
            street_width_m=8.0, chunk_size_m=16.0)


def run_cli(*args):
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    return subprocess.run(
        [sys.executable, str(TOOL)] + [str(a) for a in args],
        capture_output=True, text=True, env=env)


def run_chunk_tool(*args):
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    return subprocess.run(
        [sys.executable, str(CHUNK_TOOL)] + [str(a) for a in args],
        capture_output=True, text=True, env=env)


def snapshot(directory):
    return {path.name: path.read_bytes()
            for path in sorted(Path(directory).iterdir()) if path.is_file()}


class CityEditorTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="mgeps2_city_")
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)

    def export(self, name="cidade", **overrides):
        config = CityConfig(**dict(BASE, **overrides))
        out = self.base / name
        result = city_editor.export_city(config, out)
        return out, result

    # -- determinismo ----------------------------------------------------
    def test_same_config_same_bytes(self):
        out_a, result_a = self.export("a")
        out_b, _ = self.export("b")
        files_a = snapshot(out_a)
        files_b = snapshot(out_b)
        self.assertEqual(sorted(files_a), sorted(files_b))
        for name in files_a:
            self.assertEqual(files_a[name], files_b[name], name)
        manifest = json.loads(files_a["city_manifest.json"])
        self.assertEqual(manifest, result_a["manifest"])
        # Manifesto sem relogio nem caminho absoluto: regenerar o plano
        # e remontar o manifesto produz exatamente os mesmos bytes.
        plan = city_editor.generate_city(CityConfig(**BASE))
        artifacts = city_editor.build_chunks(plan)
        rebuilt = city_editor.manifest_bytes(
            city_editor.build_manifest(plan, artifacts))
        self.assertEqual(rebuilt, files_a["city_manifest.json"])
        self.assertNotIn(str(self.base).encode(),
                         files_a["city_manifest.json"])

    def test_different_seed_changes_city(self):
        plan_a = city_editor.generate_city(CityConfig(**BASE))
        plan_b = city_editor.generate_city(
            CityConfig(**dict(BASE, seed=8)))
        shape_a = [(b.center_m, b.footprint_m, b.height_m)
                   for b in plan_a.buildings]
        shape_b = [(b.center_m, b.footprint_m, b.height_m)
                   for b in plan_b.buildings]
        self.assertNotEqual(shape_a, shape_b)
        # Ruas nao dependem da seed.
        self.assertEqual([s.bounds_m for s in plan_a.streets],
                         [s.bounds_m for s in plan_b.streets])

    # -- parametros invalidos ---------------------------------------------
    def test_invalid_configs_raise(self):
        cases = [
            dict(seed=-1), dict(seed=2 ** 32), dict(seed=1.5),
            dict(seed=True),
            dict(width_m=0), dict(width_m=-16), dict(width_m=4096),
            dict(depth_m=float("nan")), dict(depth_m=float("inf")),
            dict(density=-0.1), dict(density=1.1),
            dict(max_height_m=0), dict(max_height_m=1000),
            dict(street_spacing_m=4), dict(street_spacing_m=1000),
            dict(street_width_m=0), dict(street_width_m=64),
            # Quarteirao de 32-20=12 ok, mas 16-12=4 < 5 nao:
            dict(street_spacing_m=16, street_width_m=12),
            # Rua mais larga que a cidade:
            dict(width_m=16, depth_m=16, street_width_m=16),
            dict(chunk_size_m=4), dict(chunk_size_m=128),
            # Chunks demais: 2048/8=256 por eixo -> 65536 chunks.
            dict(width_m=2048, depth_m=2048, chunk_size_m=8),
            dict(width_m="128"),
        ]
        for overrides in cases:
            with self.subTest(overrides=overrides):
                config = CityConfig(**dict(BASE, **overrides))
                with self.assertRaises(ValueError):
                    city_editor.validate_config(config)
                with self.assertRaises(ValueError):
                    city_editor.generate_city(config)

    def test_invalid_cli_exits_nonzero_and_writes_nothing(self):
        out = self.base / "invalida"
        for args in (["--densidade", "2"], ["--largura", "-5"],
                     ["--seed", "-1"], ["--ruas", "16",
                                         "--rua-largura", "12"],
                     ["--altura-max", "0"]):
            with self.subTest(args=args):
                result = run_cli(out, *args)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(out.exists())

    # -- semantica do mapa --------------------------------------------------
    def test_buildings_respect_streets_height_and_bounds(self):
        plan = city_editor.generate_city(CityConfig(**BASE))
        self.assertGreater(len(plan.buildings), 0)
        xmin, zmin, xmax, zmax = plan.bounds_m
        self.assertEqual((xmin, zmin, xmax, zmax),
                         (-64.0, -48.0, 64.0, 48.0))
        for building in plan.buildings:
            bx0, bz0, bx1, bz1 = building.bounds_m
            self.assertGreaterEqual(bx0, xmin)
            self.assertGreaterEqual(bz0, zmin)
            self.assertLessEqual(bx1, xmax)
            self.assertLessEqual(bz1, zmax)
            self.assertGreater(building.height_m, 0)
            self.assertLessEqual(building.height_m, BASE["max_height_m"])
            for street in plan.streets:
                sx0, sz0, sx1, sz1 = street.bounds_m
                overlaps = (bx0 < sx1 and bx1 > sx0
                            and bz0 < sz1 and bz1 > sz0)
                self.assertFalse(
                    overlaps,
                    "%s invade rua %s" % (building.building_id, street))

    def test_density_zero_one_and_monotonic(self):
        empty = city_editor.generate_city(
            CityConfig(**dict(BASE, density=0.0)))
        self.assertEqual(len(empty.buildings), 0)
        self.assertGreater(empty.lot_count, 0)
        full = city_editor.generate_city(
            CityConfig(**dict(BASE, density=1.0)))
        self.assertEqual(len(full.buildings), full.lot_count)
        low = city_editor.generate_city(
            CityConfig(**dict(BASE, density=0.3)))
        high = city_editor.generate_city(
            CityConfig(**dict(BASE, density=0.8)))
        lots_low = {b.lot_bounds_m for b in low.buildings}
        lots_high = {b.lot_bounds_m for b in high.buildings}
        self.assertTrue(lots_low.issubset(lots_high))
        self.assertLess(len(low.buildings), len(high.buildings))

    def test_street_spacing_and_height_parameters(self):
        wide = city_editor.generate_city(CityConfig(**BASE))
        dense = city_editor.generate_city(
            CityConfig(**dict(BASE, street_spacing_m=16.0,
                              street_width_m=6.0)))
        self.assertGreater(len(dense.streets), len(wide.streets))
        low = city_editor.generate_city(
            CityConfig(**dict(BASE, max_height_m=6.0)))
        self.assertTrue(all(b.height_m <= 6.0 for b in low.buildings))
        self.assertTrue(any(b.height_m > 6.0 for b in wide.buildings))

    # -- exportacao e validacao pelo chunk_tool -----------------------------
    def test_export_chunks_validate_with_chunk_tool(self):
        out, result = self.export()
        manifest = result["manifest"]
        self.assertEqual(manifest["format"], "mgeps2-city")
        self.assertEqual(manifest["config"]["seed"], BASE["seed"])
        self.assertEqual(manifest["totals"]["chunks"], 8 * 6)
        self.assertEqual(len(manifest["chunks"]), 48)
        self.assertEqual(manifest["totals"]["buildings"],
                         len(manifest["buildings"]))
        self.assertGreater(manifest["totals"]["colliders"], 0)

        coords = set()
        for entry in manifest["chunks"]:
            coords.add(tuple(entry["coord"]))
            path = out / entry["file"]
            data = path.read_bytes()
            self.assertEqual(len(data), entry["bytes"])
            self.assertEqual(hashlib.sha256(data).hexdigest(),
                             entry["sha256"])
            # Parse + validacao estrutural do proprio chunk_tool.
            info = chunk_tool.parse_and_validate(data)
            self.assertEqual((info["coord_x"], info["coord_z"]),
                             tuple(entry["coord"]))
            self.assertEqual(info["vertex_count"], entry["vertex_count"])
            self.assertEqual(info["index_count"], entry["index_count"])
            self.assertEqual(info["collider_count"],
                             entry["collider_count"])
            self.assertEqual("0x%08X" % info["checksum"],
                             entry["checksum_fnv1a"])
            # Checksum conferido na mao: FNV-1a com o campo zerado.
            zeroed = bytearray(data)
            zeroed[32:36] = b"\x00\x00\x00\x00"
            stored = struct.unpack_from("<I", data, 32)[0]
            self.assertEqual(chunk_tool.fnv1a(bytes(zeroed)), stored)
            # Geometria/colisores locais ao chunk de 16 m.
            for vertex in info["vertices"]:
                self.assertGreaterEqual(vertex[0], -1e-6)
                self.assertLessEqual(vertex[0], 16.0 + 1e-6)
                self.assertGreaterEqual(vertex[2], -1e-6)
                self.assertLessEqual(vertex[2], 16.0 + 1e-6)
                self.assertGreaterEqual(vertex[1], 0.0)
                self.assertLessEqual(vertex[1], BASE["max_height_m"])
            for box in info["colliders"]:
                self.assertGreaterEqual(box[0], -1e-6)
                self.assertLessEqual(box[3], 16.0 + 1e-6)
                self.assertGreaterEqual(box[2], -1e-6)
                self.assertLessEqual(box[5], 16.0 + 1e-6)
        self.assertEqual(len(coords), 48)
        self.assertIn((-4, -3), coords)
        self.assertIn((3, 2), coords)

        # --check e --budget do chunk_tool em subprocesso (amostra:
        # primeiro, um do meio e ultimo chunk do manifesto).
        sample = [manifest["chunks"][0], manifest["chunks"][17],
                  manifest["chunks"][-1]]
        for entry in sample:
            path = out / entry["file"]
            checked = run_chunk_tool("--check", path)
            self.assertEqual(checked.returncode, 0,
                             checked.stdout + checked.stderr)
            self.assertIn("check ok", checked.stdout)
            budget = run_chunk_tool("--budget", path)
            self.assertEqual(budget.returncode, 0,
                             budget.stdout + budget.stderr)
            self.assertIn("budget ok", budget.stdout)

    def test_density_zero_chunks_still_valid_without_colliders(self):
        out, result = self.export("vazia", density=0.0)
        self.assertEqual(result["manifest"]["totals"]["buildings"], 0)
        self.assertEqual(result["manifest"]["totals"]["colliders"], 0)
        for entry in result["manifest"]["chunks"]:
            info = chunk_tool.parse_and_validate(
                (out / entry["file"]).read_bytes())
            self.assertGreater(info["vertex_count"], 0)  # chao/ruas
            self.assertEqual(info["collider_count"], 0)

    def test_manifest_only_and_chunks_only(self):
        config = CityConfig(**BASE)
        out_m = self.base / "so_manifesto"
        result_m = city_editor.export_city(config, out_m, mode="manifest")
        self.assertEqual(sorted(p.name for p in out_m.iterdir()),
                         ["city_manifest.json"])
        self.assertFalse(
            result_m["manifest"]["export"]["chunk_files_exported"])
        # Os checksums do manifesto sao os dos chunks que seriam
        # gerados: conferir contra uma exportacao completa.
        out_full, result_full = self.export("completa")
        self.assertEqual(
            [c["sha256"] for c in result_m["manifest"]["chunks"]],
            [c["sha256"] for c in result_full["manifest"]["chunks"]])

        out_c = self.base / "so_chunks"
        city_editor.export_city(config, out_c, mode="chunks")
        names = sorted(p.name for p in out_c.iterdir())
        self.assertNotIn("city_manifest.json", names)
        self.assertTrue(all(n.endswith(".mgck") for n in names))
        self.assertEqual(len(names), 48)

        with self.assertRaises(ValueError):
            city_editor.export_city(config, self.base / "x", mode="zip")

    def test_existing_output_needs_force_and_force_cleans_stale(self):
        out, _ = self.export()
        with self.assertRaises(ValueError):
            city_editor.export_city(CityConfig(**BASE), out)
        stale = out / "chunk_+099_+099.mgck"
        stale.write_bytes(b"velho")
        keep = out / "nota.txt"
        keep.write_text("nao apagar", encoding="utf-8")
        city_editor.export_city(
            CityConfig(**dict(BASE, width_m=64.0, depth_m=64.0)),
            out, force=True)
        self.assertFalse(stale.exists())
        self.assertTrue(keep.exists())
        manifest = json.loads(
            (out / "city_manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["totals"]["chunks"], 16)
        chunks = [p for p in out.iterdir() if p.suffix == ".mgck"]
        self.assertEqual(len(chunks), 16)

    # -- CLI ------------------------------------------------------------------
    def test_cli_portuguese_flags_and_preview(self):
        out = self.base / "cli"
        result = run_cli(
            out, "--seed", "7", "--largura", "128",
            "--profundidade", "96", "--densidade", "0.65",
            "--altura-max", "36", "--ruas", "32", "--rua-largura", "8",
            "--previa")
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        self.assertIn("cidade gerada", result.stdout)
        self.assertIn("chunks=48", result.stdout)
        self.assertIn("#", result.stdout)
        self.assertIn("=", result.stdout)
        # CLI e API geram os mesmos bytes para a mesma configuracao.
        out_api, _ = self.export("api")
        self.assertEqual(snapshot(out), snapshot(out_api))

    def test_cli_english_aliases(self):
        out = self.base / "cli_en"
        result = run_cli(
            out, "--seed", "3", "--width", "64", "--depth", "64",
            "--density", "0.5", "--max-height", "20",
            "--street-spacing", "32", "--street-width", "8",
            "--format", "manifest")
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        manifest = json.loads(
            (out / "city_manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["config"]["seed"], 3)
        self.assertEqual(manifest["totals"]["chunks"], 16)
        self.assertEqual(sorted(p.name for p in out.iterdir()),
                         ["city_manifest.json"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
