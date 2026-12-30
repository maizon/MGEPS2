#!/usr/bin/env python3
"""Testes host do tools/texture_tool.py (so stdlib).

Gera PPM/PGM sinteticos em diretorio temporario (/tmp) e cobre:
roundtrip 4bpp/8bpp/rgba32, --check valido e corrompido (1 byte),
erro de quantizacao zero com poucas cores, --report com VRAM
conferida, determinismo e entrada invalida rejeitada (magic errado,
raster truncado, dimensao nao-potencia-de-2, maxval != 255).

Uso: python3 tests/test_texture_tool.py
Sai != 0 se qualquer teste falhar (unittest) e imprime o resumo.
"""

import importlib.util
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "texture_tool.py"

_spec = importlib.util.spec_from_file_location("texture_tool", TOOL)
texture_tool = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(texture_tool)


def run_tool(*args):
    return subprocess.run(
        [sys.executable, str(TOOL)] + [str(a) for a in args],
        capture_output=True, text=True)


def write_ppm(path, width, height, pixels):
    raster = bytes(component for pixel in pixels for component in pixel)
    path.write_bytes(b"P6\n# sintetico\n%d %d\n255\n" % (width, height)
                     + raster)
    return path


def write_pgm(path, width, height, grays):
    path.write_bytes(b"P5\n%d %d\n255\n" % (width, height) + bytes(grays))
    return path


def few_color_pixels(width=16, height=16):
    """4 cores exatas em xadrez: cabe em qualquer paleta, erro zero."""
    colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
    return [colors[(x + y) % len(colors)]
            for y in range(height) for x in range(width)]


def gradient_pixels(width=32, height=32):
    """Gradiente com muitas cores: forca quantizacao de verdade."""
    return [(x * 255 // (width - 1), y * 255 // (height - 1),
             (x + y) * 255 // (width + height - 2))
            for y in range(height) for x in range(width)]


class TextureToolTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="mgeps2_texture_")
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def convert(self, source, format_name, name="saida.mgtx"):
        output = self.dir / name
        result = run_tool(source, output, "--format", format_name)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return output, result

    # -- roundtrip ----------------------------------------------------
    def test_roundtrip_all_formats_exact_with_few_colors(self):
        pixels = few_color_pixels()
        source = write_ppm(self.dir / "poucas.ppm", 16, 16, pixels)
        for format_name in ("4bpp", "8bpp", "rgba32"):
            with self.subTest(format=format_name):
                output, _result = self.convert(
                    source, format_name, "poucas_%s.mgtx" % format_name)
                check = run_tool("--check", output)
                self.assertEqual(check.returncode, 0,
                                 check.stdout + check.stderr)
                self.assertIn("check ok", check.stdout)
                info = texture_tool.parse_and_validate(output.read_bytes())
                self.assertEqual(info["width"], 16)
                self.assertEqual(info["height"], 16)
                self.assertEqual(info["format"], format_name)
                # Poucas cores: decodificado identico ao original.
                self.assertEqual(info["pixels"], pixels)
                if format_name == "rgba32":
                    self.assertEqual(info["palette_count"], 0)
                    self.assertEqual(info["total_bytes"], 32 + 16 * 16 * 4)
                else:
                    self.assertEqual(info["palette_count"], 4)
                    self.assertTrue(all(
                        index < 4 for index in info["indices"]))

    def test_roundtrip_gradient_quantizes_and_stays_valid(self):
        pixels = gradient_pixels()
        self.assertGreater(len(set(pixels)), 256)
        source = write_ppm(self.dir / "gradiente.ppm", 32, 32, pixels)
        for format_name, limit in (("4bpp", 16), ("8bpp", 256)):
            with self.subTest(format=format_name):
                output, result = self.convert(
                    source, format_name, "grad_%s.mgtx" % format_name)
                info = texture_tool.parse_and_validate(output.read_bytes())
                self.assertLessEqual(info["palette_count"], limit)
                self.assertTrue(all(
                    index < info["palette_count"]
                    for index in info["indices"]))
                # Quantizacao real: nem todo pixel sobrevive exato,
                # mas o erro medio reportado e pequeno e nao-zero.
                self.assertNotEqual(info["pixels"], pixels)
                self.assertIn("erro de quantizacao: medio", result.stdout)
                _palette, _indices, mean_error, max_error = \
                    texture_tool.quantize(pixels, limit)
                self.assertGreater(mean_error, 0.0)
                self.assertGreaterEqual(max_error, mean_error)
                self.assertLess(mean_error, 64.0)

    def test_pgm_input_becomes_gray_rgb(self):
        grays = [(x * 16 + y) % 256 for y in range(8) for x in range(8)]
        source = write_pgm(self.dir / "cinza.pgm", 8, 8, grays)
        output, _result = self.convert(source, "rgba32", "cinza.mgtx")
        info = texture_tool.parse_and_validate(output.read_bytes())
        self.assertEqual(info["pixels"],
                         [(gray, gray, gray) for gray in grays])

    def test_conversion_is_deterministic(self):
        source = write_ppm(self.dir / "gradiente.ppm", 32, 32,
                           gradient_pixels())
        first, _r1 = self.convert(source, "8bpp", "um.mgtx")
        second, _r2 = self.convert(source, "8bpp", "dois.mgtx")
        self.assertEqual(first.read_bytes(), second.read_bytes())

    # -- erro zero com poucas cores ------------------------------------
    def test_zero_quantization_error_with_few_colors(self):
        pixels = few_color_pixels()
        for palette_size in (16, 256):
            palette, indices, mean_error, max_error = \
                texture_tool.quantize(pixels, palette_size)
            self.assertEqual(len(palette), 4)
            self.assertEqual(mean_error, 0.0)
            self.assertEqual(max_error, 0.0)
            self.assertEqual([palette[i] for i in indices], pixels)
        source = write_ppm(self.dir / "poucas.ppm", 16, 16, pixels)
        _output, result = self.convert(source, "4bpp")
        self.assertIn("erro de quantizacao: medio 0.000, maximo 0.000",
                      result.stdout)

    # -- --check --------------------------------------------------------
    def test_check_rejects_one_corrupted_byte(self):
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        output, _result = self.convert(source, "8bpp")
        data = bytearray(output.read_bytes())
        data[-1] ^= 0xFF  # 1 byte dos dados de pixel
        corrupted = self.dir / "corrompida.mgtx"
        corrupted.write_bytes(bytes(data))
        result = run_tool("--check", corrupted)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("checksum nao bate", result.stderr)

    def test_check_rejects_index_out_of_palette(self):
        # Adultera um indice e recalcula o checksum: a rejeicao tem
        # que vir da faixa da paleta, nao do checksum.
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        output, _result = self.convert(source, "8bpp")
        data = bytearray(output.read_bytes())
        first_pixel = 32 + 4 * 4  # header + paleta de 4 cores
        data[first_pixel] = 200   # paleta so tem 4 cores
        data[28:32] = b"\x00\x00\x00\x00"
        struct.pack_into("<I", data, 28, texture_tool.fnv1a(bytes(data)))
        bad = self.dir / "indice_ruim.mgtx"
        bad.write_bytes(bytes(data))
        result = run_tool("--check", bad)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("fora da paleta", result.stderr)

    def test_check_rejects_truncated_and_wrong_magic(self):
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        output, _result = self.convert(source, "rgba32")
        data = output.read_bytes()
        truncated = self.dir / "truncada.mgtx"
        truncated.write_bytes(data[:len(data) // 2])
        result = run_tool("--check", truncated)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("truncado", result.stderr)

        wrong = self.dir / "errada.mgtx"
        wrong.write_bytes(b"XXXX" + data[4:])
        result = run_tool("--check", wrong)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("magic errado", result.stderr)

    # -- --report -------------------------------------------------------
    def test_report_vram_and_error_numbers(self):
        # 16x16, 4 cores: 4bpp = 128 + 4*4 = 144; 8bpp = 256 + 16 =
        # 272; rgba32 = 1024. Erro zero nos tres (cabe na paleta).
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        result = run_tool("--report", source)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("4 cores unicas", result.stdout)
        self.assertIn("144 B", result.stdout)
        self.assertIn("272 B", result.stdout)
        self.assertIn("1024 B", result.stdout)
        self.assertIn("0.000", result.stdout)

    def test_report_on_mgtx(self):
        source = write_ppm(self.dir / "gradiente.ppm", 32, 32,
                           gradient_pixels())
        output, _result = self.convert(source, "4bpp")
        result = run_tool("--report", output)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("32x32 4bpp", result.stdout)
        self.assertIn("gravado", result.stdout)
        self.assertIn("erro n/a", result.stdout)

    # -- entrada invalida ----------------------------------------------
    def test_invalid_inputs_rejected(self):
        cases = {
            # magic que nao e P6/P5
            "magic.ppm": b"P3\n2 2\n255\n" + bytes(12),
            # raster curto para 4x4 RGB (precisa 48, tem 10)
            "truncado.ppm": b"P6\n4 4\n255\n" + bytes(10),
            # 12 nao e potencia de 2
            "npot.ppm": b"P6\n12 16\n255\n" + bytes(12 * 16 * 3),
            # maxval diferente de 255
            "maxval.ppm": b"P6\n4 4\n65535\n" + bytes(4 * 4 * 3),
            # lixo depois do raster
            "lixo.pgm": b"P5\n4 4\n255\n" + bytes(17),
        }
        for name, data in cases.items():
            with self.subTest(name=name):
                source = self.dir / name
                source.write_bytes(data)
                output = self.dir / (name + ".mgtx")
                result = run_tool(source, output, "--format", "8bpp")
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn("erro:", result.stderr)
                self.assertFalse(output.exists())

    def test_missing_input_file_rejected(self):
        result = run_tool(self.dir / "nao_existe.ppm",
                          self.dir / "saida.mgtx")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("erro:", result.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
