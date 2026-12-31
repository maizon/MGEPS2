# Mapa real — arquitetura modular (missão suprema realista)

Separação engine / demo / pipeline / assets, baseline preservado:

| Camada | Onde | Papel |
|---|---|---|
| Engine | `src/`, `src/platform/ps2/main.c` | batch VU1, física, menu, HUD. Não sabe de OSM. |
| Demo | `src/platform/ps2/realmap_demo.h` | cena do mapa real; consome dados assados, emite nos coletores VU1 existentes. |
| Pipeline | `tools/osm_map_bake.py` (PC) | OSM + DEM → projeção, simplificação (Douglas-Peucker), classificação, quantização int16 → `crato_baked.h` + OBJ de inspeção. |
| Assets | `assets/realmap/` | JSON OSM (ODbL), DEM SRTM, `ATTRIBUTION.md`, OBJ. |
| Baseline | mundo procedural em `main.c` | intacto; menu **GRAFICOS > MAPA REAL CRATO** alterna. Backup pré-missão em `mgeps2-provas/suprema-realista/main.c.antes`. |

## Cena demonstrativa (centro de Crato–CE, 300×300 m)

- 247 prédios reais (footprint OSM) extrudados: fachada texturizada
  com UV por perímetro, cornija, telhado de duas águas ou laje,
  AO na base, sombra projetada no relevo, backface culling por parede.
- Ruas reais como ribbons sobre o terreno: calçada, asfalto
  texturizado (UV ao longo da via), faixa central, postes com
  luminária e árvores de rua determinísticas.
- Terreno SRTM 25×25 (425–442 m): cor por altura/inclinação
  (terra seca → verde → rocha), normais do relevo, sem emenda de chunk.
- Praças reais (Praça Francisco Sá, Largo Júlio Saraiva): gramado
  seguindo o relevo + árvores com tronco afunilado e copa em
  3 volumes com normal radial (Gouraud VU1), rochas/arbustos.
- Spawn na Praça Francisco Sá, boneco CC0 em 3ª pessoa, carro
  estacionado; colisão XZ contra prédios reais; chão do boneco e
  do carro seguem `rm_height()` (relevo real).
- LOD/culling: detalhe <58 m, simples até 112 m (fog 35–95 m),
  frustum por prédio/célula, árvores <62 m. Orçamento estimado
  da cena: ~3–6k tri visíveis + boneco 4.263 tri, tudo VU1.

## Regenerar

```sh
python3 tools/osm_map_bake.py assets/realmap/crato_centro_osm.json \
  assets/realmap/crato_centro_dem_srtm.json \
  src/platform/ps2/crato_baked.h \
  --obj assets/realmap/crato_centro.obj \
  --size 300 --center -7.2339 -39.4090
```

Outro bairro/cidade: baixar novo recorte Overpass (`out geom;`
com building/highway/leisure) + DEM OpenTopoData e repetir.
Limites honestos: altura de prédio sem tag é estimativa; DEM
SRTM 90 m suavizado não reproduz meio-fio; interiores, tráfego
real e missões continuam fora desta cena.
