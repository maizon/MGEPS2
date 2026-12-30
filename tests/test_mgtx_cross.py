#!/usr/bin/env python3
"""Prova cruzada C x Python do formato .mgtx (so stdlib).

Mesmo padrao da prova cruzada do chunk (Makefile: chunk_tool.py gera
o .mgck e o test_chunk_io.c valida o arquivo), automatizado:

  1. gera PPMs sinteticos em diretorio temporario (/tmp);
  2. converte com o tools/texture_tool.py nos formatos 4bpp, 8bpp e
     rgba32 (poucas cores = paleta exata, gradiente = quantizacao
     de verdade, e um 1x1 para o nibble de preenchimento do 4bpp);
  3. compila tests/test_mgtx.c + src/mgtx.c com
     cc -std=c99 -Wall -Wextra -Werror -O2 -Iinclude;
  4. roda o binario C sobre cada .mgtx gerado e confere o resumo
     impresso (dimensoes, formato, paleta, bytes, checksum, VRAM e
     primeiro/ultimo pixel RGBA) contra o parse_and_validate do
     proprio texture_tool.py;
  5. um .mgtx com 1 byte corrompido tem que ser rejeitado pelo C
     (exit != 0), igual ao --check do Python.

Uso: python3 tests/test_mgtx_cross.py
Sai != 0 se qualquer teste falhar (unittest) e imprime o resumo.
"""

import importlib.util
import re
import shutil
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

SUMMARY_RE = re.compile(
    r"textura (\d+)x(\d+) (\w+) paleta=(\d+) bytes=(\d+) "
    r"checksum=0x([0-9A-Fa-f]{8}) vram=(\d+)")
PIXELS_RE = re.compile(
    r"primeiro pixel RGBA=\((\d+),(\d+),(\d+),(\d+)\) "
    r"ultimo pixel RGBA=\((\d+),(\d+),(\d+),(\d+)\)")


def write_ppm(path, width, height, pixels):
    raster = bytes(component for pixel in pixels for component in pixel)
    path.write_bytes(b"P6\n%d %d\n255\n" % (width, height) + raster)
    return path


def few_color_pixels(width=16, height=16):
    colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
    return [colors[(x + y) % len(colors)]
            for y in range(height) for x in range(width)]


def gradient_pixels(width=32, height=32):
    return [(x * 255 // (width - 1), y * 255 // (height - 1),
             (x + y) * 255 // (width + height - 2))
            for y in range(height) for x in range(width)]


class MgtxCrossTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="mgeps2_mgtx_cross_")
        cls.dir = Path(cls.tmp.name)
        compiler = shutil.which("cc") or shutil.which("gcc")
        if compiler is None:
            raise unittest.SkipTest("sem cc/gcc para compilar o teste C")
        cls.binary = cls.dir / "test_mgtx"
        result = subprocess.run(
            [compiler, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
             "-Iinclude", "tests/test_mgtx.c", "src/mgtx.c",
             "-o", str(cls.binary)],
            cwd=ROOT, capture_output=True, text=True)
        if result.returncode != 0:
            raise AssertionError(
                "compilacao do teste C falhou:\n"
                + result.stdout + result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def convert(self, source, format_name, name):
        output = self.dir / name
        result = subprocess.run(
            [sys.executable, str(TOOL), str(source), str(output),
             "--format", format_name],
            capture_output=True, text=True)
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        return output

    def check_in_c(self, mgtx_path):
        """Roda o C sobre o arquivo e confere contra o Python."""
        info = texture_tool.parse_and_validate(mgtx_path.read_bytes())
        result = subprocess.run([str(self.binary), str(mgtx_path)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        self.assertIn("arquivo ok no C", result.stdout)

        summary = SUMMARY_RE.search(result.stdout)
        self.assertIsNotNone(summary, result.stdout)
        (width, height, format_name, palette_count, total_bytes,
         checksum, vram_bytes) = summary.groups()
        self.assertEqual(int(width), info["width"])
        self.assertEqual(int(height), info["height"])
        self.assertEqual(format_name, info["format"])
        self.assertEqual(int(palette_count), info["palette_count"])
        self.assertEqual(int(total_bytes), info["total_bytes"])
        self.assertEqual(int(checksum, 16), info["checksum"])
        self.assertEqual(int(vram_bytes), info["vram_bytes"])

        pixels = PIXELS_RE.search(result.stdout)
        self.assertIsNotNone(pixels, result.stdout)
        values = [int(v) for v in pixels.groups()]
        self.assertEqual(tuple(values[:3]), info["pixels"][0])
        self.assertEqual(values[3], 255)
        self.assertEqual(tuple(values[4:7]), info["pixels"][-1])
        self.assertEqual(values[7], 255)
        return info

    def test_few_colors_all_formats(self):
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        for format_name in ("4bpp", "8bpp", "rgba32"):
            with self.subTest(format=format_name):
                output = self.convert(
                    source, format_name, "poucas_%s.mgtx" % format_name)
                info = self.check_in_c(output)
                # Poucas cores: o C expandiu exatamente o original.
                self.assertEqual(info["pixels"], few_color_pixels())

    def test_gradient_quantized_formats(self):
        source = write_ppm(self.dir / "gradiente.ppm", 32, 32,
                           gradient_pixels())
        for format_name, limit in (("4bpp", 16), ("8bpp", 256)):
            with self.subTest(format=format_name):
                output = self.convert(
                    source, format_name, "grad_%s.mgtx" % format_name)
                info = self.check_in_c(output)
                self.assertLessEqual(info["palette_count"], limit)

    def test_1x1_4bpp_padding_nibble(self):
        # 1 pixel em 4bpp: contagem impar, nibble alto e
        # preenchimento 0; Python grava, C aceita e expande.
        source = write_ppm(self.dir / "um.ppm", 1, 1, [(12, 34, 56)])
        output = self.convert(source, "4bpp", "um.mgtx")
        info = self.check_in_c(output)
        self.assertEqual(info["pixels"], [(12, 34, 56)])

    def test_corrupted_byte_rejected_by_c_and_python(self):
        source = write_ppm(self.dir / "poucas.ppm", 16, 16,
                           few_color_pixels())
        output = self.convert(source, "8bpp", "integra.mgtx")
        data = bytearray(output.read_bytes())
        data[-1] ^= 0xFF
        corrupted = self.dir / "corrompida.mgtx"
        corrupted.write_bytes(bytes(data))

        with self.assertRaises(texture_tool.TextureError):
            texture_tool.parse_and_validate(bytes(data))
        result = subprocess.run([str(self.binary), str(corrupted)],
                                capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("REJEITADO pelo C", result.stdout)
        self.assertIn("checksum nao bate", result.stdout)

    def test_c_battery_also_passes(self):
        # Sem argumento o binario roda a bateria completa do C.
        result = subprocess.run([str(self.binary)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        self.assertIn("checks passaram", result.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
