# Arquitetura do renderer MGEPS2 — consolidação PS2

**Estado:** especificação de engenharia e plano de migração incremental.  
**Base auditada:** `main` em `96f7bcc21403f78f5ffb07fc06979a745c767675` (2026-12-31).  
**Objetivo:** combinar princípios comprovados em Tyra, AthenaEnv, PS2SDK/gsKit e Project Liberty sem copiar implementação, código, assets ou formatos proprietários.

Este documento não declara a engine equivalente ou superior a essas referências. Define o caminho verificável para chegar lá sem sacrificar a demo funcional.

## 1. Decisões de arquitetura

### 1.1 Pipeline de responsabilidades

| Etapa | Responsabilidade | Regra |
|---|---|---|
| Cena/EE | Scene graph leve, transformação de objetos, seleção de LOD, ordenação por material e visibilidade grosseira | Não duplicar transformações por vértice que possam ser feitas com segurança no VU1 |
| VU0 | Núcleos matemáticos vetoriais curtos e síncronos quando o custo de setup compensa | Não mover trabalho para VU0 sem benchmark comparativo |
| Preparação EE | Validação de entrada, clipping de segurança, construção de lotes e fallback | Nenhum overflow pode corromper o pacote ou desaparecer sem contador |
| VIF1/VU1 | Transformação de vértices, iluminação por vértice, fog, STQ e emissão GIF | Entrada/saída documentadas em qwords; limites verificados antes do DMA |
| DMA/GIF | Transferência e ordenação de pacotes | Buffer não pode ser reutilizado até a conclusão/fence correspondente |
| GS | Rasterização, blending, depth e textura | Alocação VRAM explícita; upload e amostragem devem concordar no formato/endereço |

O EE continua responsável por orquestrar o frame. VU0 não é uma GPU extra e VU1 não substitui o GS: cada unidade recebe somente tarefas cujo custo total (preparo + sincronização + execução) foi medido como vantajoso.

### 1.2 Contrato VU1 atual que deve ser preservado

A implementação atual usa:
- dois buffers EE de staging `vu_input[2]`, alinhados a 64 bytes;
- entrada de 22 qwords de constantes e 3 qwords por vértice;
- limite declarado de 163 vértices por lote, limitado pela memória VU1;
- saídas GIF emitidas pelo microprograma via `XGKICK`;
- coletores separados por material e coletores separados para alpha/sombra;
- strips registrados separadamente da região de triângulos em lista;
- fallback CPU para geometrias que não passam na guarda VU1.

Esses valores são parte do contrato, não números para alterar isoladamente. Qualquer mudança exige atualizar conjuntamente o assembler, empacotador EE, buffers, limites, testes e documentação.

### 1.3 Política de clipping

1. Culling por objeto/submesh antes do trabalho por triângulo.
2. Triângulos totalmente dentro da região segura seguem pelo caminho rápido VU1.
3. Triângulos que cruzam near/far ou limites que o shader não resolve corretamente usam clipping CPU de referência.
4. Interpolação no clipping preserva posição, normal, UV, cor e alpha.
5. O caminho CPU é fallback de correção, não deve ser silenciosamente removido para aumentar FPS.
6. Degenerados, valores não finitos e `w` inválido são rejeitados antes de escrever slots GS.

**Importante:** o PS2 não possui clipping de triângulo equivalente ao pipeline moderno de GPU. ADC/clip flag do VU1 é uma técnica de rejeição/guarda, não substitui clipping geométrico completo.

## 2. Arquitetura de geometria a consolidar

A engine já possui malhas indexadas no núcleo, fila de renderização, coletores por material e buffers de staging. A migração deve conectar essas peças sem reconstruir a cena inteira por vértice a cada frame.

### Fase A — malha residente e comandos

- Definir `mge_gpu_mesh`/estrutura equivalente com vértices, índices, bounds, material e estado de residência.
- Manter dados de origem imutáveis durante o frame.
- Criar comandos de draw com referência à malha, transformação, material e bounds.
- Ordenar opacos por material/texture page; transparências por profundidade, preservando a ordem necessária.
- Converter índices em streams VU1 em blocos limitados; não pressupor que o VU1 consome index buffer diretamente.
- Reutilizar buffers de transformação quando a malha e a transformação não mudarem.

### Fase B — batching e submissão

- Agrupar por shader/flags, material, textura/CLUT e estado GS compatível.
- Separar opacos, alpha, sombras e efeitos com regras explícitas de ordenação.
- Criar um único ponto de submissão para VIF1/VU1/DMA/GIF.
- Adotar double/triple buffering apenas quando o fence provar que o buffer anterior já pode ser reutilizado.
- Quando um lote atingir capacidade, dividir antes da emissão ou fazer flush seguro; nunca sobrescrever memória nem continuar a emitir parcialmente um polígono.

### Fase C — visibilidade e LOD

- Bounds por objeto e submesh.
- Frustum culling antes de expandir índices.
- LOD por distância e orçamento de tela, com histerese para evitar popping.
- Occlusion culling somente quando o custo e a validade temporal forem comprovados; não introduzir dependência de depth readback caro.
- Streaming preditivo continua separado do renderer: chunk indisponível deve ter fallback determinístico e não bloquear o frame.

## 3. VRAM e materiais

O GS tem 4 MiB de VRAM. O orçamento deve ser centralizado e contabilizado em bytes:
- framebuffers e depth;
- texturas residentes;
- CLUTs;
- mipmaps;
- buffers temporários e alinhamento.

Cada textura deve registrar formato PSM, dimensões, TBW, TBP/endereço em bytes, CLUT, níveis mip e tamanho real. O cache deve usar alocação/evicção explícita e impedir que um upload substitua memória ainda referenciada por um pacote pendente.

Não ativar mipmapping ou paletização automaticamente em todos os materiais: escolher por classe de material e distância, medir qualidade e tráfego de VRAM.

## 4. Sincronização obrigatória

Cada submissão recebe um identificador de frame/lote. O estado precisa distinguir:
- preparado no EE;
- enviado ao DMA;
- VIF1 consumiu o pacote;
- VU1 terminou;
- GIF terminou de consumir a saída;
- GS terminou o passe, quando aplicável.

Não confundir `DMA iniciado` com `buffer liberado`. A política de fence deve refletir os mecanismos reais do PS2SDK usados pelo projeto; não introduzir espera global se uma espera por canal/estado for suficiente.

## 5. Observabilidade e orçamento

O profiler deve expor, por frame:
- tempo EE de culling, preparação, clipping e submissão;
- quantidade de objetos/submeshes visíveis;
- triângulos enviados por CPU e VU1;
- vértices rejeitados por clipping;
- lotes por material/textura;
- overflow/fallback e motivo;
- bytes enviados por DMA;
- espera/fence VIF1, GIF e GS;
- uso/evicção de VRAM;
- tempo total e FPS.

Contadores devem ser acumulativos por frame e não alterar o caminho quente quando o overlay estiver desligado. PC/PCSX2 e PS2 real são perfis separados.

## 6. Testes de aceitação

### Host (determinísticos)
- Paridade CPU/VU1 de posição, depth, STQ e cor em transformações, escalas, rotações e limites.
- Clipping nos seis planos, incluindo triângulos atravessando near/far e cantos.
- Preservação de atributos interpolados (normal/UV/RGBA/AO).
- Triângulos degenerados, NaN/Inf e `w <= 0`.
- Limites exatos de buffers: capacidade -1, capacidade, capacidade +1.
- Lotes mistos lista/strip, reinício ADC e overflow.
- Ordenação opaca/transparente e troca de material.
- VRAM: alocação, alinhamento, fragmentação, evicção e referências pendentes.

### Build PS2
- `dvp-as` monta o microprograma sem warnings não explicados.
- ELF e ISO OPL são gerados.
- Verificação de símbolos, alinhamento e tamanho de programa/dados VU.
- Nenhuma mudança de ABI entre EE e VU1 sem atualização de ambos os lados.

### Validação visual
- Cena de referência com grade, checkerboard, depth ramp, UV ramp, normais RGB e geometria nas seis bordas do frustum.
- Capturas com câmera parada e movimento contínuo para revelar popping, buracos, spikes, z-fighting e divergência CPU/VU1.
- Testar PCSX2 e console real; uma build verde não é prova visual no hardware.

## 7. Estratégia de referência — aprender sem copiar

- **Tyra:** estudar separação entre pipeline estático/dinâmico, culling por mesh, clipping VU1 rápido versus clipping EE, sincronização e gestão de texturas. A documentação pública lista renderização VU1, morph, culling simples/preciso e matemática VU0.
- **AthenaEnv:** estudar API de renderização 3D VU1, scene organization, carregamento assíncrono e separação de subsistemas.
- **PS2SDK/gsKit:** usar como fonte normativa para DMA, VIF, GIF, GS, modos de vídeo e alocação de VRAM.
- **Project Liberty:** estudar streaming por chunks, LOD, orçamento de memória e fallback de mundo.

Não copiar código, assets, formatos internos ou nomes de implementação. Antes de qualquer incorporação literal de código de terceiros, revisar licença, autoria e compatibilidade. A meta é uma implementação própria, testada contra contratos públicos de hardware.

## 8. Critério para declarar pronto

| Estado | Evidência mínima |
|---|---|
| Implementado | Código integrado e revisão concluída |
| Compila | Build host e PS2 concluído |
| Testado no host | Testes determinísticos passam |
| Testado no emulador | Cena de aceitação executada e capturada |
| Validado no PS2 real | Executado em console, captura e métricas registradas |

Nenhum item de renderização pode ser marcado como validado no hardware apenas por CI verde.

## 9. Ordem de execução

1. Instrumentar e reproduzir todos os drops/overflows atuais.
2. Fechar testes de clipping e contrato de lote VU1.
3. Auditar sincronização e lifetime dos buffers VIF1/DMA/GIF.
4. Introduzir comandos de draw e geometria residente por trás do caminho atual.
5. Migrar um material opaco por vez para o novo caminho; comparar captura e contadores.
6. Migrar terreno/ruas/fachadas; manter fallback conhecido.
7. Migrar alpha/sombras/efeitos separadamente.
8. Implementar cache de textura/VRAM com fences.
9. Medir EE/VU0/VU1/DMA/GIF/GS no emulador e console.
10. Só então remover caminhos legados comprovadamente redundantes.

**Regra de segurança:** cada etapa deve ser reversível, compilar isoladamente e preservar uma cena de referência. Não fazer reescrita total do renderer em um único commit.
