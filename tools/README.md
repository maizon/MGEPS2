# Ferramentas (PC)

- `chunk_tool.py` — gera chunk de teste determinístico no formato
  próprio `.mgck` (mesmo layout do C, prova cruzada nos testes),
  valida com `--check` e imprime relatório de orçamento RAM/VRAM e
  tempo de leitura estimado por mídia (USB/DISCO/HDD).
- `make_iso.py` — monta ISO9660 de boot PS2 (só stdlib, determinística)
  a partir do ELF: `SYSTEM.CNF;1` + executável como `MGES_001.00;1`.
  Uso e estado honesto do boot em `docs/ISO_BOOT.md`; estrutura
  conferida por `tests/test_make_iso.py`.

Planejado: conversor de malha externa e validador de mundo.
