#!/usr/bin/env python3
"""Testes host do tools/chunk_tool.py (so stdlib).

Cobre --budget (ok e estourado), --report com numeros conferidos,
--check rejeitando indice fora da faixa / NaN / truncamento e a
compatibilidade com o chunk do modo padrao (grid 33: 1089 vertices,
6144 indices, 2048 triangulos, 16 colisores, 59848 bytes).

Uso: python3 tests/test_chunk_tool.py
"""

import importlib.util
import math
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "chunk_tool.py"

_spec = importlib.util.spec_from_file_location("chunk_tool", TOOL)
chunk_tool = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(chunk_tool)


def run_tool(*args):
    return subprocess.run(
        [sys.executable, str(TOOL)] + [str(a) for a in args],
        capture_output=True, text=True)


class ChunkToolTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="mgeps2_chunk_")
        self.addCleanup(self.tmp.cleanup)
        self.chunk = Path(self.tmp.name) / "chunk.mgck"
        result = run_tool(self.chunk)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.data = self.chunk.read_bytes()

    def write_adulterated(self, name, mutate):
        """Grava copia adulterada com checksum recalculado.

        Recalcular o checksum isola a validacao estrutural: a rejeicao
        tem que vir do conteudo, nao do checksum.
        """
        data = bytearray(self.data)
        mutate(data)
        data[32:36] = b"\x00\x00\x00\x00"
        struct.pack_into("<I", data, 32, chunk_tool.fnv1a(bytes(data)))
        path = Path(self.tmp.name) / name
        path.write_bytes(bytes(data))
        return path

    # -- compatibilidade com o modo padrao -------------------------------
    def test_default_chunk_check_ok(self):
        self.assertEqual(len(self.data), 59848)
        result = run_tool("--check", self.chunk)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("check ok", result.stdout)
        self.assertIn("1089", result.stdout)
        self.assertIn("6144", result.stdout)

    def test_default_chunk_parse_numbers(self):
        info = chunk_tool.parse_and_validate(self.data)
        self.assertEqual(info["vertex_count"], 1089)
        self.assertEqual(info["index_count"], 6144)
        self.assertEqual(info["collider_count"], 16)
        self.assertEqual(info["total_bytes"], 59848)
        self.assertEqual(len(info["vertices"]), 1089)
        self.assertEqual(len(info["indices"]), 6144)
        self.assertEqual(len(info["colliders"]), 16)

    # -- --budget ---------------------------------------------------------
    def test_budget_ok_defaults(self):
        result = run_tool("--budget", self.chunk)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("budget ok", result.stdout)
        # RAM do chunk e limites padrao documentados.
        self.assertIn("59848 bytes / limite 1048576 bytes", result.stdout)
        # Atlas 256x256x4 com mipmaps: teto(262144 * 4/3) = 349526.
        self.assertIn("349526 bytes / limite 524288 bytes", result.stdout)
        self.assertIn("1089 / limite 16384", result.stdout)
        self.assertIn("6144 / limite 49152", result.stdout)
        self.assertIn("tempo de carga DISCO", result.stdout)
        self.assertNotIn("ESTOURO:", result.stdout)

    def test_budget_overflow_lists_each_and_exits_nonzero(self):
        result = run_tool(
            "--budget", self.chunk,
            "--max-ram-bytes", 1000,
            "--max-vram-bytes", 1000,
            "--max-vertices", 10,
            "--max-indices", 10,
            "--max-colliders", 1,
            "--max-load-seconds", "0.000001")
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("budget FALHOU: 6 estouro(s)", result.stdout)
        for name in ("RAM do chunk", "VRAM de textura estimada", "vertices",
                     "indices", "colisores", "tempo de carga DISCO"):
            self.assertIn("ESTOURO: %s" % name, result.stdout)

    def test_budget_obj_input(self):
        result = run_tool("--budget", ROOT / "tests" / "cubo.obj")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("OBJ convertido", result.stdout)
        self.assertIn("budget ok", result.stdout)

    def test_budget_custom_texture_estimate(self):
        # Sem mipmaps e atlas 128x128x1: VRAM estimada = 16384 bytes.
        result = run_tool("--budget", self.chunk,
                          "--texture-width", 128, "--texture-height", 128,
                          "--texture-bytes-per-pixel", 1, "--no-mipmaps",
                          "--max-vram-bytes", 16384)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("16384 bytes / limite 16384 bytes", result.stdout)

    def test_estimate_texture_vram_unit(self):
        info = chunk_tool.parse_and_validate(self.data)
        self.assertEqual(
            chunk_tool.estimate_texture_vram_bytes(info, 256, 256, 4, True),
            349526)
        self.assertEqual(
            chunk_tool.estimate_texture_vram_bytes(info, 256, 256, 4, False),
            262144)
        sem_uv = dict(info, vertices=[(0.0,) * 8])
        self.assertEqual(
            chunk_tool.estimate_texture_vram_bytes(sem_uv, 256, 256, 4, True),
            0)

    # -- --report ---------------------------------------------------------
    def test_report_numbers(self):
        result = run_tool("--report", self.chunk)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        out = result.stdout
        self.assertIn("vertices : 1089", out)
        self.assertIn("indices  : 6144", out)
        self.assertIn("triangulos: 2048", out)
        self.assertIn("colisores: 16", out)
        # Bytes por secao: 40 + 1089*32 + 6144*4 + 16*24 = 59848.
        self.assertIn("header   : 40 bytes", out)
        self.assertIn("vertices : 34848 bytes", out)
        self.assertIn("indices  : 24576 bytes", out)
        self.assertIn("colisores: 384 bytes", out)
        self.assertIn("total    : 59848 bytes", out)
        # Terreno de teste: 64 m x 64 m centrado na origem.
        self.assertIn("bounds x: -32.000 .. 32.000 (64.000 m)", out)
        self.assertIn("bounds z: -32.000 .. 32.000 (64.000 m)", out)
        self.assertIn("area XZ  : 4096.000 m2", out)
        # 2048 triangulos / 4096 m2 = 0.5 triangulo/m2.
        self.assertIn("densidade: 0.5000 triangulos/m2", out)
        # Streaming pelos perfis do chunk_io.h (DISCO = 2,75 MiB/s).
        smb_seconds = 59848 / (11 * 1024 * 1024 // 4)
        self.assertIn("DISCO: %.4f s (2.75 MiB/s, 2 ticks" % smb_seconds, out)
        self.assertIn("USB: %.4f s" % (59848 / (750 * 1024)), out)
        self.assertIn("HDD: %.4f s" % (59848 / (18 * 1024 * 1024)), out)

    # -- --check estrutural ----------------------------------------------
    def test_check_rejects_index_out_of_range(self):
        index_offset = 40 + 1089 * 32  # primeiro indice, apos os vertices
        path = self.write_adulterated(
            "indice_ruim.mgck",
            lambda d: struct.pack_into("<I", d, index_offset, 1089))
        result = run_tool("--check", path)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("fora da faixa", result.stderr)
        self.assertIn("1089 >= 1089 vertices", result.stderr)

    def test_check_rejects_nan_position_and_uv(self):
        cases = [
            ("nan_pos.mgck", 40, "posicao.x"),          # 1o vertice, x
            ("nan_uv.mgck", 40 + 24, "uv.u"),           # 1o vertice, u
            ("inf_normal.mgck", 40 + 12, "normal.x"),   # 1o vertice, nx
        ]
        for name, offset, component in cases:
            with self.subTest(name=name):
                value = math.inf if name.startswith("inf") else math.nan
                path = self.write_adulterated(
                    name,
                    lambda d, o=offset, v=value:
                        struct.pack_into("<f", d, o, v))
                result = run_tool("--check", path)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(component, result.stderr)
                self.assertIn("nao finito", result.stderr)

    def test_check_rejects_truncated_section(self):
        path = Path(self.tmp.name) / "truncado.mgck"
        path.write_bytes(self.data[:len(self.data) // 2])
        result = run_tool("--check", path)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("truncado", result.stderr)

    def test_check_rejects_obj_without_explicit_flag(self):
        # Compatibilidade: --check puro exige .mgck, nao converte OBJ.
        result = run_tool("--check", ROOT / "tests" / "cubo.obj")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("magic errado", result.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
