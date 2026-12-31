# REBIRTH Visual Tests — MGEPS2

Laboratório: build EQUIV=1, cena congelada, CPU/VU1/CPU por
frames, marcador de fase, sequência de 10 prints analisada
(hash/fase/validade), métricas MAE/RMSE/PSNR/SSIM/canais/
regiões/divergentes contra piso CPUxCPU (tools/
vu1_image_compare.py). Matriz completa em VU1_TEST_MATRIX.md.
Meta inicial: MAE<3, SSIM>0,98, bias~0, sem regiões >8 extensas.
Print antigo apaga ao partir para outra rodada (regra Maicon).
