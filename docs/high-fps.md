# Alto FPS (`--high-fps`) — CE-KR (ULKS-46190)

O jogo continua rodando a **59,94 Hz** (lógica, áudio, entrada, janelas de julgamento e pontuação intactos). Em telas acima de 60 Hz (75, 90, 120, 144, 240+ Hz) com **Vulkan direct present**, o presenter redesenha o quadro entre dois vblanks extrapolando as notas da pista até a linha de julgamento, sem adicionar latência de entrada.

## Opções
| Opção | Valores | Padrão | CLI do host | Variável de ambiente | Chave `launcher.json` |
|---|---|---|---|---|---|
| Alto FPS | `auto`, `off`, `on`, ou taxa > 60 Hz (`75`, `90`, `120`, `144`, `240`...) | `auto` | `--high-fps` | `EMOTIONALSENSE_METRO_HIGH_FPS` | `high_fps` |
| Posição exata das notas | `on`, `off` | `on` | `--exact-notes` | `EMOTIONALSENSE_METRO_EXACT_NOTES` | `exact_notes` |

- `auto` (padrão): liga em telas de taxa fixa e desliga em **VRR** (que já segue os quadros do jogo).
- Tela de até `62 Hz` no Linux e no Windows (desde 2026-12-23; no Android desde a 0.1.1, `psp_render_high_fps_60`): o presenter ritma como `75 Hz`, e cada quadro mostra as notas onde estarão na hora da tela. Testado pelo usuário numa TV de 60 Hz; no Android ainda não medido em aparelho. No Windows liga desde a 0.1.1 (linha abaixo).
- **Windows (0.1.1): `auto` volta a ligar, só com `present_wait`** (sem ele, `renderer.log` diz por que ficou desligado; `on` e taxa numérica ainda podem cair à metade). Na 0.1.0 o jogo caía a 37/60 fps em 75 Hz e a 29,7 em 60 Hz: um quadro esperando a tela prendia a cópia do jogo atrás dele na fila única. Agora o presenter só manda o próximo quando a tela mostrou o anterior (`EMOTIONALSENSE_PRESENT_AHEAD`, padrão `0` no Windows e `off` nos demais). RTX 3060 em VM, 2026-12-24: CE e BS a 59,6 no jogo, 75 na tela a 75 Hz e 59,6 a 60 Hz, sem recuo. No BS a 60 Hz, `pub_wait` fica em ~960 ms/s sem perda de ritmo. Não medido em AMD, Intel nem Windows fora de VM.
- `EMOTIONALSENSE_METRO_HIGH_FPS_RATE=<Hz>` (ou passar taxa numérica em `--high-fps 120`) força o ritmo de referência do presenter.
- **VRR** (`--vrr auto|on|off`, `EMOTIONALSENSE_METRO_VRR`, `launcher.json:vrr`, opção no launcher e no menu do jogo, só PC): o `auto` só detecta onde o sistema informa (GNOME/gamescope). No Windows responde "cannot tell" e trata a tela como fixa; com G-Sync/FreeSync, usar `on` (o alto FPS `auto` então fica desligado).
- Requer renderer **Vulkan** com apresentação direta; em `software` ou `present=copy` fica desligado.

## Posição exata das notas (`--exact-notes`, ligada por padrão desde a 0.1.1)
Sem ela, o presenter **adivinha** quais desenhos são notas, comparando dois quadros. Com ela, o jogo diz: `game/lane.c` intercepta o desenho de cada nota, nota longa e linha de compasso e marca o quad (`hfps_mark`, `psprecomp/hfps.h`) com o lugar dele no tick exato. Vale nos dois jogos; também na opção do menu, com o jogo aberto.
- `y = linha - (tick da nota - tick exato) * velocidade * 48 / ticks por tempo + 3`, a conta do próprio jogo. O tick exato é o inteiro do `ScorePlayer` mais a fração do timer de 1 ms (`+12` ms por tick, `+16` ms que faltam).
- A marca é feita na alocação dos vértices, antes de o GE poder desenhar, e só vale se o retângulo desenhado for o mesmo.
- **Nota curta no topo:** o jogo só desenha a nota curta quando a borda de baixo dela já está na tela, e a imagem mostrada fica até 3 vblanks adiante: ela surgia de 10 a 20 px abaixo do topo, na altura do COMBO. `metro_lane_note` (no gancho de chamadas, `METRO_RA_LANE_SHORT`) desce a nota que chega nos próximos 4 vblanks para passar no teste do jogo, e `RECT_4COL` devolve o retângulo ao lugar, acima da tela. Medido no CE a 480 px/s e 90 Hz: a primeira imagem tem a borda de baixo em 3,4 px (antes 20). As linhas de compasso têm o mesmo teste, contra um 0 que o laço guarda em `f24`: `metro_lane_bars` (`METRO_RA_LANE_BARS`) o troca pelos mesmos 4 vblanks acima da tela (3,0 px, antes 19).
- A pista mantém o atraso médio que já tinha em relação à música (`xj_mark_delay`): ligar a opção não muda o acerto de `audio_offset`.
- Medido em 2026-12-24 (Linux, gamescope sem janela, 60/75/120/144 Hz, 3 músicas por jogo): erro mediano 0,00 px, p99 0,02 px, passo entre quadros da tela com desvio de 0,04 a 0,2 ms. Sem a opção, 6 a 10 % dos corpos de nota longa ficam mais de 2 px fora do lugar e, no BS, 15 a 19 % das notas param enquanto a velocidade muda.
- Conferir: `EMOTIONALSENSE_METRO_LANE_LOG`, `EMOTIONALSENSE_HFPS_LOG` com `EMOTIONALSENSE_HFPS_LOG_ALL=1` e `EMOTIONALSENSE_PHASE_LOG` na mesma pasta, depois `scripts/study/lane_check.py <pasta>`.

## Fórmula e constantes medidas no CE-KR (`game/hfps.c`, `game/editions/ce_kr.h`)
- Callback `motion_cb` registrado em `psp_render_set_hfps_motion`:
  - `active = 1` **apenas** quando `METRO_SCENE_WORD == 0x19` (`MainGame`) e `ScorePlayer` state (`+0x30D28`) `== 1` (nunca em pausa `2`, menus ou tela de resultado).
  - `vy = (bpm_cur / 60.0f) * K * cur_speed / 59.94f` (pixels por vblank em `480×272`), lendo `bpm_cur` (`+0x30D1C`) e `cur_speed` (`Panel + 0x1A30`).
  - `K = 48.0f` (`METRO_LANE_K`, confirmado também no C gerado em `0x00050C08`).
  - `line_y = 199.0f` (`METRO_LANE_LINE_Y`, linha vermelha de julgamento em `y = 196..201`).

Medição em 2 músicas do CE-KR (quadros `480×272` consecutivos, `1.0x` e `2.0x`):
- Música 1 (`Love mode`, `120.0 BPM`) @ `2.0x`: medido `3.2059 px/vb`, previsto `3.2032 px/vb` (erro `0.0027 px/vb`, `K = 48.040`).
- Música 2 (`150.0 BPM`) @ `1.0x`: medido `1.9974 px/vb`, previsto `2.0020 px/vb` (erro `0.0046 px/vb`, `K = 47.890`).

## Como testar no monitor de alto refresh
```bash
emotionalsense-metro --data ~/.local/share/emotionalsense-metro/ce_kr --renderer vulkan --high-fps auto
# ou forçando taxa / log de velocidade:
EMOTIONALSENSE_METRO_PERF=1 EMOTIONALSENSE_METRO_HFPS_LOG=1 emotionalsense-metro ... --high-fps 144
```

## Subpixel na pista e GNOME + VRR (Rodada 13)
- Em `game/host.c`, `psp_set_scene_source_ptr(0, 0, METRO_SCENE_WORD)` + `psp_set_scene_gameplay_id(METRO_SCENE_MAINGAME)` ativam a precisão subpixel (1/16 px em `psprecomp/src/hle/ge.c`) durante `MainGame` (`0x19`) acima de 1x, eliminando arredondamento de ±1 px na base do journal e quedas para `hold`/`repeat` no Alto FPS (75 Hz e 120 Hz com 0% de presents cruas durante notas ativas e avanço monotônico verificado quadro a quadro).
- Em monitores **VRR** no GNOME Mutter (Wayland + NVIDIA) onde a tela cheia a 60 Hz apague vídeo/áudio HDMI/DP por *direct scanout*, use `EMOTIONALSENSE_VRR=off` (ou `--high-fps 75` junto de `EMOTIONALSENSE_VRR=off`) para manter a taxa fixa com Alto FPS ativo, ou `SDL_VIDEODRIVER=x11` / `EMOTIONALSENSE_VSYNC=0` (`MAILBOX`) para diagnóstico.

## Hold notes, borda de UV >1x e fluidez sem notas na pista (Rodadas 14–15)
- **Borda de textura >1x (`psprecomp/src/render_vulkan.c`):** acima de 1x com filtro bilinear, draws com UVs inteiramente dentro de `[0, tex_w/h]` forçam `clamp`, evitando que o feixe vermelho das teclas (`086f1fc0`) envolva a borda inferior para o topo em `--internal-scale 2+`.
- **Corpos de *hold notes* (`psprecomp/src/hfps.c`):** a regra `grow == 1` aceita `u->y1 <= mo->line_y + 18.0f` (`217.0` com `line_y = 199.0`), cobrindo tanto o clamp do P3 (`207.0`) quanto o do CE-KR (`215.5`, logo acima da tampa inferior `215.5..220.0`) e excluindo o feixe das teclas (`y1 = 220.0`) em `vy` alto.
- **Pista vazia no início/entre frases (`psprecomp/src/vk_present_impl.h`):** `g_xj_ready` permanece ativo enquanto `r->mo.active` (`MainGame`, `sp_state == 1`) mesmo quando `r->nmov == 0`, evitando congelamentos de `hold` (`XF_HOLD_VB`) e quedas para `not-ready` no BGA/apresentação durante trechos sem notas.
- **Quadros repetidos pelo guest no início da música (`psprecomp/src/hfps.c`, `psprecomp/src/vk_present_impl.h`):** quando o guest publica um quadro consecutivo com `dy == 0` nas unidades da pista (`moved == 0`, `lane_on`), o `hfps_plan` propaga `lane = 1`, `sy = mo->vy`, `grow` e `capy` apenas para unidades efetivamente estacionárias (`dx == 0, dy == 0`), e `xj_publish` preserva `vb`/`t_pub_us` anteriores, mantendo o avanço monotônico sem recuos nem saltos de `2x`.
- **Dígitos de combo estáveis após *holds* em velocidade alta (`psprecomp/src/hfps.c`):** o *matcher* de pista rejeita unidades que no quadro anterior estavam paradas (`!p->lane && abs(dy) < 0.5`) ou subindo (`dy < -0.5`), impedindo que o *bounce* dos dígitos do combo em `3.0x` (`vy ≈ 5 px/vb`) seja classificado como `lane = 1` nem propagado pelo *carry-forward* quando `moved == 0`.

## Black Square (Round 33)
`METRO_HAS_HFPS_MOTION` is on in the BS with `K = 48.0` (the note position code `0x0006844C` is the CE's `0x00050C08`; measured: 1.5x at 156 BPM scrolls 3.0 px per vblank over eight consecutive guest frames, prediction 3.123) and `line_y = 202.0` (the red judgment line is the CE's sprite 3 pixels lower, rows 199..204 against 196..201). Checked on a 75 Hz monitor with `EMOTIONALSENSE_HFPS_SHOT_EXTRA=both`: the extra frame carries the notes ahead of the real one by `phase * vy` (7.5 px at phase 2.31, vy 3.2), the real frames equal the raw ones, no 75 Hz present without an extra. Only that capture was taken; a frame-by-frame monotonic check as in Round 13 and a 120 Hz run were not done on the BS.
