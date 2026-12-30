# Plataforma PS2 (fase 2)

Aqui entra a camada que fala com o hardware, separada do núcleo portátil:

- `video` — modo de vídeo GS, double buffering, vsync
- `vu1` — microprograma próprio de transformação/iluminação/fog
- `dma` — envio de batches prontos para o VU1/GS
- `pad` — DualShock: analógicos, botões, vibração
- `audio` — SPU2: efeitos e streaming de música/voz
- `storage` — leitura assíncrona (disco/USB/SMB/HDD via OPL)
- `memorycard` — save

Nada aqui ainda: primeiro o núcleo, depois o triângulo. Sem código de
terceiros — só a API pública do PS2SDK e o nosso desenho.
