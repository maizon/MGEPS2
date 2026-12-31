#!/usr/bin/env python3
"""Pacote OPL pronto p/ copiar: ISO em CD/ + alternativa USBExtreme (ul.*).

Por que dois metodos: no codigo do OPL (supportbase.c), ISO com nome
antigo MGES_001.00.<TITULO>.iso na pasta CD lista so pelo nome, sem
abrir a imagem. Se mesmo assim nao listar, o problema esta fora da
ISO (pasta/dispositivo/prefixo/cache/fragmentacao) -- o formato
USBExtreme (ul.cfg + ul.<CRC>.MGES_001.00.00 na RAIZ) e listado por
outro caminho (sbReadList le ul.cfg) e serve de plano B.

Uso:
    python3 tools/make_opl_package.py <iso> <pasta_saida>

Gera em <pasta_saida>:
    CD/MGES_001.00.MGEPS2.iso        metodo A (copiar pasta CD p/ raiz)
    ALTERNATIVO-UL/ul.cfg            metodo B (copiar CONTEUDO p/ raiz)
    ALTERNATIVO-UL/ul.<CRC>.MGES_001.00.00
    LEIA-ME-OPL.txt
"""
import hashlib
import struct
import sys
from pathlib import Path

GAME_ID = "MGES_001.00"
TITLE = "MGEPS2"
ISO_NAME = "%s.%s.iso" % (GAME_ID, TITLE)
MEDIA_CD = 0x12  # SCECdPS2CD


def usba_crc32(name):
    """CRC do OPL (USBA_crc32, src/system.c) reproduzido fielmente.

    Inclui as peculiaridades: tabela invertida (crctab[255-table]),
    XOR quando o MSB NAO esta setado e o byte NUL final processado.
    Aritmetica em 32 bits com sinal, como no C.
    """
    def s32(v):
        v &= 0xFFFFFFFF
        return v - 0x100000000 if v >= 0x80000000 else v

    crctab = [0] * 256
    crc = 0
    for table in range(256):
        crc = s32(table << 24)
        for _ in range(8):
            if crc < 0:
                crc = s32(crc << 1)
            else:
                crc = s32((crc << 1) ^ 0x04C11DB7)
        crctab[255 - table] = crc
    data = name.encode("ascii") + b"\x00"
    count = 0
    while True:
        byte = data[count]
        count += 1
        crc = s32(crctab[byte ^ ((crc >> 24) & 0xFF)]
                  ^ ((crc << 8) & 0xFFFFFF00))
        if not (data[count - 1] != 0 and count <= 32):
            break
    return crc & 0xFFFFFFFF


def ul_cfg_record(name=TITLE, startup=GAME_ID, parts=1, media=MEDIA_CD):
    """Registro de 64 bytes do ul.cfg (USBExtreme_game_entry_t)."""
    rec = bytearray(64)
    rec[0:len(name)] = name.encode("ascii")          # name[32]
    rec[32:35] = b"ul."                              # magic[3]
    rec[35:35 + len(startup)] = startup.encode("ascii")  # startup[12]
    rec[47] = parts
    rec[48] = media
    rec[53] = 0x08                                   # Byte08
    return bytes(rec)


README = """MGEPS2 no OPL - LEIA-ME
=======================

METODO A (principal): ISO na pasta CD
-------------------------------------
1. Extraia o zip.
2. Copie a pasta CD inteira para a RAIZ do pendrive/SD (FAT32),
   ficando assim:  CD/MGES_001.00.MGEPS2.iso
   NAO renomeie o arquivo. NAO coloque na pasta DVD (imagem de
   ~4 MB e midia CD; na DVD o OPL trata como outro tipo).
3. No OPL: Settings > USB device start mode = AUTO (ou MANUAL e
   aperte X em "USB Games"). Salve as configuracoes.
4. Se nao listar: apague games.bin de dentro das pastas CD e DVD
   (cache velho da lista), feche e abra o OPL de novo.
5. Arquivo fragmentado pode nao abrir: copie para pendrive recem-
   formatado FAT32 ou desfragmente o arquivo.

METODO B (se o A nao listar): USBExtreme na raiz
------------------------------------------------
1. Apague a ISO do metodo A (pra nao duplicar na lista).
2. Copie o CONTEUDO de ALTERNATIVO-UL (ul.cfg + ul.*.00) para a
   RAIZ do pendrive, fora de qualquer pasta.
   ATENCAO: se ja existir um ul.cfg seu na raiz, NAO sobrescreva
   (os outros jogos somem da lista) - nesse caso use o metodo A.
3. Abra o OPL na lista do dispositivo USB: aparece como MGEPS2.

Se nenhum listar, o problema nao e a ISO: confira se o dispositivo
esta ativado no OPL, se esta olhando a lista certa (USB/SMB/MX4SIO),
se ha prefixo/subpasta configurado e se o pendrive e FAT32 com uma
particao so. Mande foto da tela do OPL + versao do OPL.
"""


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 2:
        print(__doc__)
        return 2
    iso_path, out = Path(argv[0]), Path(argv[1])
    iso = iso_path.read_bytes()
    if len(iso) % 2048 or iso[16 * 2048 + 1:16 * 2048 + 6] != b"CD001":
        print("erro: nao parece ISO9660 de setores 2048", file=sys.stderr)
        return 2
    (out / "CD").mkdir(parents=True, exist_ok=True)
    (out / "ALTERNATIVO-UL").mkdir(parents=True, exist_ok=True)
    (out / "CD" / ISO_NAME).write_bytes(iso)
    crc = usba_crc32(TITLE)
    chunk = "ul.%08X.%s.00" % (crc, GAME_ID)
    (out / "ALTERNATIVO-UL" / chunk).write_bytes(iso)
    (out / "ALTERNATIVO-UL" / "ul.cfg").write_bytes(ul_cfg_record())
    (out / "LEIA-ME-OPL.txt").write_text(README, encoding="utf-8")
    print("pacote em %s" % out)
    print("  A: CD/%s (%d bytes)" % (ISO_NAME, len(iso)))
    print("  B: ALTERNATIVO-UL/ul.cfg + %s (CRC %08X)" % (chunk, crc))
    print("  sha256 ISO: %s" % hashlib.sha256(iso).hexdigest())
    return 0


if __name__ == "__main__":
    sys.exit(main())
