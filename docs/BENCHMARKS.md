# Benchmarks — linha de base ECC

Medições no PC (gcc -O2), só para detectar regressão do núcleo.
**Não provam desempenho no PS2** — isso é a fase 2, no alvo.

## 2026-12-30 — núcleo v0.1

| Teste | Antes | Depois | Nota |
| --- | --- | --- | --- |
| arena alloc x200000 | 0,58 ms | 0,58 ms | já era O(1) |
| culling x200000 | 2,58 ms | 2,63 ms | ruído de medição |
| chunk priority x200000 | 2,31 ms | 2,36 ms | ruído de medição |
| stream fill/drain x1562 | 107,30 ms | **11,70 ms** | fila ordenada, pop O(1): ~9x mais rápido |

Regra: regressão acima de 5% em qualquer linha bloqueia a entrega
até explicar ou corrigir (ver `GARANTIA_ECC.md`).
