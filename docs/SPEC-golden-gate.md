# SPEC — Visual "Golden Gate" para `cutefish-spotlight`

> **Estado:** rascunho para aprovação (nenhum código foi alterado ainda).
> **Escopo:** especificação visual, óptica, de animações e de interação baseada nas gravações e capturas de referência anexadas, mantendo intactos o motor de busca, o indexador e o estilo atual.

---

## 1. Fontes medidas e metodologia

| ID | Arquivo original | Tipo | Resolução | Duração / Taxa | Conteúdo |
|---|---|---|---:|---|---|
| **V1** | `Screen_Recording_2026-12-18_at_22.03.36.mp4` | H.264 `yuv420p` | `990 × 542` | `17,228 s` / 1311 quadros (contêiner 120 Hz, VFR ~76 fps médio) | Busca de ações (`"new remind"`), zoom de câmera do gravador (`0,9–2,2 s`), limpeza da busca expandindo a lista (`6,97–7,25 s`), rolagem de ações agrupadas e corte seco para o papel de parede (`~16,5 s`). |
| **V2** | `Screen_Recording_2026-12-18_at_22.04.10.mp4` | H.264 `yuv420p` | `990 × 542` | `5,923 s` / 676 quadros (contêiner 120 Hz, cadência efetiva ~24 fps ≈ 41,6 ms/passo) | Escala de câmera **constante** e quadro limpo do papel de parede (`f_0010`) usado como referência de subtração/desfoque. Contém: **abrir pílula**, **expandir menu (4 linhas)**, **trocar para grade de aplicativos (7 col.)** e **trocar para lista de ações**. |
| **I1** | `media_1797642967416_b79c31f4.webp` | WebP | `1024 × 817` | estática | Pílula + vão + cartão de 4 linhas (`Applications ⌘1`, `Files ⌘2`, `Actions ⌘3`, `Clipboard ⌘4`) sobre fundo espacial escuro. |
| **I2** | `media_1797642967554_0045aab1.jpg` | JPEG | `600 × 400` | estática | Pílula + vão + cartão de 4 linhas sobre fundo geométrico azul/roxo escuro. |
| **I3** | `media_1797642967526_0f4fcbbe.webp` | WebP | `1024 × 279` | estática | Pílula em português (`"Busque ou pergunte"`) com **brilho do cursor** sobre fundo colorido listrado. |
| **I4** | `media_1797642967590_c2604b61.jpg` | JPEG | `1024 × 377` | estática | Pílula (`"Search or Ask"`) com **brilho do cursor** sobre fundo de cerejeira. |

**Metodologia e limitações:**
- Todos os quadros foram extraídos com `ffmpeg -vsync 0` e carimbos `pts_time` via `ffprobe`.
- A silhueta externa (pílula, cartões, vão e raios) foi medida pelo salto de gradiente `|Δ(I - I_bg)|` fora da sombra externa, cruzando **V2** (`f_0010` sem UI) com **I1–I4**.
- Desfoque (`σ`) e transmitância/tintura foram ajustados por mínimos quadrados contra o papel de parede limpo `V2/f_0010.png` usando o modelo linear `C_obs = a · (G_σ * C_bg) + (1 - a) · C_tint` em regiões livres de texto.
- Os I-frames periódicos de H.264 (picos isolados a cada 120 quadros, `maxpx ≈ 13–28`) foram descartados da análise de animação.
- **Limitação temporal:** o vídeo-fonte dentro do contêiner 120 Hz avança em passos de ~41,6 ms (~24 fps), portanto a precisão de início/fim das curvas é de **±20 ms**. Na transição V2 `Menu → Grade` houve um quadro repetido (`f464 == f469`, hold de 41,6 ms).

---

## 2. Estado atual do visual (`cutefish-spotlight` 3.4.0)

Resumo baseado em [README.md](file:///home/fabriciort/Developer/cutefish-search/README.md), [CMakeLists.txt](file:///home/fabriciort/Developer/cutefish-search/CMakeLists.txt), [config.h](file:///home/fabriciort/Developer/cutefish-search/src/spotlight/config.h) e [overlay.cpp](file:///home/fabriciort/Developer/cutefish-search/src/overlay.cpp):

- **Arquitetura de build:** `overlay` é um executável separado (`src/overlay.cpp`), linkado **apenas** em `Cutefish::Toolkit` (não linka `spotlight_core` e **não lê** `SpotlightConfig` — logo `theme`, `surface_effect`, `window_width=680` e `window_height=62` de `config.h` hoje **não são consumidos** pelo overlay). Comunicação com o residente via linhas JSON em `stdin`/`stdout`.
- **Geometria atual:** superfície única conectada `640 × 56` (`pill = 640`, `header = 56`, razão `11,43 : 1`). Não há vão entre a barra de busca e o painel de resultados/grade.
  - Linhas: `rowHeight = 54`, `page = 7`, ícone `34 × 34` em `x=22`, título `16 px` (`weight 500–550`), detalhe `13 px`.
  - Filtros contextuais: `filterHeight = 40`, até 6 chips (`max 124 × 27`, raio `10`).
  - Grade de Aplicativos: **5 colunas** (`cellWidth = 124`, `cellHeight = 96`, ícone `56 × 56`, rótulo `13 px`), até 3 seções em visão geral (`sectionHeight = 156`, `sectionTitle = 48`), altura total `530 px` (3 seções) ou `452 px` (expandida/sem seções, 4 linhas).
  - Prévia: altura fixa `442 px`, imagem `592 × 244` (`PreserveAspectFit`).
- **Material e vidro atual (`overlay.cpp:686-690`, `769-777`):**
  - Pede `Window::setBackgroundGlass(material)` com `blurSigma = 8`, `displacement = 22`, `saturation = 1.35`, `specularIntensity = 0.35`, `rim = 1`, `tint = dark ? 0.1 : 0.98`, `tintAlpha = 0.28`.
  - Demais campos de `GlassMaterial` ficam nos defaults do compositor (`bevel=14`, `depth=16`, `ior=1.7`, `profile=2.5`, `chroma=0.05`, `lightAngle=50`, `shininess=42`, `sheen=0`, `ambientOcclusion=0`, `ambientOcclusionRadius=4`).
  - Por cima do vidro do compositor, o cliente pinta um gradiente vertical suave (`0x202226` no escuro, `0xf9fbff` no claro, alpha `0.26 → 0.17` com vidro nativo, ou `0.91 → 0.86` + borda branca `1 px` alpha `96/255` em fallback).
  - A forma (`outline = contour()`) é aplicada em `setBodyShape(outline)` e `setBackgroundBlurShape(outline)`, com `setBackgroundBlur({0,0,pill,h}, 0)`.
- **Interação de botões de modo atual:** ao mover o ponteiro sobre a pílula vazia, `morph(1)` destaca **4 botões circulares** que se separam à direita da pílula (`pitch = 66`, raio `28`, `reveal` 210 ms para abrir / 167 ms para fechar), e `expand` redimensiona a altura em `366 ms` usando amostragem por keyframes da demo antiga do macOS 26.
- **Cursor atual:** `TextField` padrão com `setCaretWidth(2)` e sem brilho/halo; sem ícone de microfone; lupa à esquerda (`!mode`) ou ícone de modo (`mode > 0`).

---

## 3. Capacidade de desfoque no `cutefish-compositor`

**Resposta curta: sim, o `cutefish-compositor` já suporta desfoque de fundo e o material completo *Liquid Glass*, e o `overlay.cpp` hoje só usa parte do potencial.**

Evidências verificadas em `/usr/include/cutefish-toolkit/ui/window.h` (linhas 98–126, 221–246, 258–263) e no binário instalado `cutefish-compositor 1.0~git20261217075041.1a7754b` (`cutefish_surface_blur_v1`, `./src/render/backdrop_filter.cpp`):

| Recurso de `cutefish_surface_blur_v1` | Default do compositor | Usado hoje no `overlay.cpp`? | Observação para o Golden Gate |
|---|---:|---|---|
| `blurSigma` | `1.2` | Sim (`8`) | Compatível com o desfoque medido em V2 (`~7–11 px` escalado para `H=56`). Pode variar por estado (ex.: `8–12`). |
| `bevel` | `14` | Não (default) | Controla a largura da lente/chanfro nas bordas. |
| `depth` | `16` | Não (default) | Profundidade da refração no chanfro. |
| `ior` | `1.7` | Não (default) | Índice de refração da lente. |
| `profile` | `2.5` | Não (default) | Perfil *squircle* da curva da borda. |
| `displacement` | `36` | Sim (`22`) | Deslocamento UV da refração na borda. |
| `chroma` | `0.05` | Não (default) | Dispersão cromática R/G/B (`1 ± uChroma`). |
| `lightAngle` | `50` | Não (default) | Ângulo da fonte de luz especular. |
| `specularIntensity` | `0` | Sim (`0.35`) | Brilho especular na borda. |
| `shininess` | `42` | Não (default) | Nitidez do pico especular. |
| `sheen` | `0` | Não (default) | Brilho difuso direcional (`pow(dot(N, L), 1.65)`). |
| `ambientOcclusion` / `ambientOcclusionRadius` | `0` / `4` | Não (default) | Escurecimento suave interno junto à borda. |
| `saturation` | `1.0` | Sim (`1.35`) | Boost de saturação do fundo desfocado. |
| `tintRed/Green/Blue`, `tintAlpha` | `1,1,1` / `0.12` | Sim (`0.1` / `0.28`) | Uniforme no objeto inteiro; **não** faz gradiente vertical nativo (deve ser sobreposto no Skia). |
| `rim` | `0` | Sim (`1`) | Borda luminosa + brilho interno (`uRim`, `uRimReflects`). |
| `setBackgroundBlurShape(path)` (`set_shape`) | retângulo | Sim (contorno único) | Header documenta: *"Several subpaths blur several areas; the blur rect must cover them."* |

**Limitações reais e alternativas:**
1. **Dois corpos separados (pílula + vão + cartão) com materiais *diferentes***:
   - *Tentativa 1 (1 janela):* passar um `Path` com 2 subpaths (pílula e cartão separados pelo vão) em `setBackgroundBlurShape` + `setBodyShape` e aplicar a vinheta preta vertical na pílula via Skia (`LinearGradient`) e o tint mais claro no cartão. **Precisa ser validado no compositor real** se `setBackgroundGlass` aplica `rim`/chanfro/refração individualmente em cada subpath e com boa estética (sem artefato entre eles).
   - *Alternativa se 1 janela falhar ou se o cartão precisar de `blurSigma`/`tint` distintos da pílula:* usar **duas superfícies Wayland** (ou janela pai + `Window::createPopup` / `Subsurface` com `GlassMaterial` independente — lembrando que `setSubsurfaceBlur` desfoca *subsurfaces abaixo* da janela, útil para vídeos/docs internos).
2. **Brilho/desfoque do cursor (intra-janela):** o compositor só desfoca o que está *atrás* da janela. O halo luminoso do cursor é renderizado **dentro** da janela via Skia (`Painter::canvas()` com `SkMaskFilter`/blur radial ou duas camadas de gradiente/elipse aditivas, ou `BlurredCopy`/`FastBlurredCopy` do próprio toolkit).
3. **Fallback fora do Wayland / `--headless` / sem vidro nativo (`!host.backgroundGlassAvailable()`):** gradiente sólido/opaco em Skia com borda especular fina `1 px` e sombra desenhada via `Painter::drawOuterShadow`.
4. **Gradiente escuro vertical da pílula:** como `GlassMaterial::tint*` é uniforme, o efeito assinatura do Golden Gate (preto quase sólido no topo → vidro translúcido quente/claro na base) é desenhado pelo `Painter` sobre o vidro do compositor (`LinearGradient::vertical` dentro do `Path` da pílula).

---

## 4. Dimensões e geometria medidas

Observação crucial: **todas** as 4 fontes de pílula mostram uma barra compacta de razão **`W : H ≈ 6,0 : 1`** (enquanto o `cutefish-spotlight` atual usa `640 × 56`, razão `11,43 : 1`). Por isso a tabela traz o valor medido bruto, a razão normalizada em relação a `H_pill` e duas projeções concretas para decisão.

### 4.1 Silhuetas externas

| Elemento | V2 bruto (`990×542`) | Referência cruzada (I1/I2/I3/I4) | Razão (`× H_pill`) | Projeção `H=56` | Projeção `H=64` |
|---|---:|---:|---:|---:|---:|
| **Pílula (largura × altura)** | `210 × 35 px` (`W/H = 6,000`) | I2: `518×85` (`6,09`), I3: `725×120` (`6,04`), I4: `907×154` (`5,89`) | `6,00 × 1,00` | `336 × 56` | `384 × 64` |
| **Raio da pílula** | `17,5 px` (cápsula) | cápsula completa em I1–I4 | `0,50` | `28` | `32` |
| **Vão pílula ↔ cartão** | `5 px` (`y=203..207`) | I1: `18/152 = 0,118`, I2: `10/85 = 0,118` | `0,12 – 0,14` | `7 – 8` | `8 – 9` |
| **Cartão Menu (4 linhas)** | `211 × 85,5 px` | I1: `H = 380/152 = 2,50` | `1,00 W × 2,44–2,50 H` | `336 × 140` | `384 × 160` |
| **Cartão Grade (7 colunas)** | `343 × 209,5 px` | — (V2 apenas) | `1,633 W × 5,99 H` (`9,80 H × 5,99 H`) | `549 × 335` | `627 × 383` |
| **Cartão Lista (Ações)** | `211 × 197,5 px` | — (V2 apenas; V1 mostra lista maior ao rolar) | `1,00 W × 5,64 H` | `336 × 316` | `384 × 361` |
| **Raio dos cantos do cartão** | `~11–12 px` (`R=11,5`) | I1: `~48–52 / 152 = 0,32–0,34` | `0,32 – 0,34` | `18 – 19` | `21 – 22` |

> Se a largura da pílula **for mantida em `640 px`** (ver §9, Pergunta 1), recomenda-se **não** multiplicar o cartão da grade por `1,633` (daria `1045 px`), mas sim decidir explicitamente uma largura máxima confortável (ex.: `640 px` ou `780–840 px`).

### 4.2 Métricas internas

| Componente | V2 bruto (`H_pill = 35 px`) | I1 bruto (`H_pill = 152 px`) | Razão (`× H_pill`) | Projeção `H=56` | Projeção `H=64` |
|---|---:|---:|---:|---:|---:|
| **Menu — passo entre linhas** | `19,0 px` (`y=222, 240, 259, 279`) | `86 px` (`y=294, 380, 466, 552`) | `0,54 – 0,57` | `31 – 32` | `35 – 36` |
| **Grade — colunas** | `7` | — | fixo | `7` (ou `5`, §9) | `7` (ou `5`, §9) |
| **Grade — passo horizontal** | `46,5 px` (`x_c = 178..457`) | — | `1,33` | `74` | `85` |
| **Grade — passo vertical** | `~43 px` (`y_top = 236, 284, 324, 366`) | — | `~1,23` | `~69` | `~79` |
| **Grade — margem lateral externa** | `~20 px` (`178-12-146`) | — | `0,57` | `32` | `37` |
| **Grade — tamanho do ícone** | `24 × 24 px` | — | `0,69` | `38 × 38` | `44 × 44` |
| **Grade — faixa de categorias (chips)** | `~16 px` (`y=212..226`) | — | `~0,46` | `26` | `29` |
| **Lista — altura do ícone da linha** | `~14 px` | — | `~0,40` | `22` | `26` |
| **Lista — badge `"Add quick keys"`** | `~36 × 7 px` (`x=380..414`) | — | `1,03 × 0,20` | `58 × 12` | `66 × 13` |
| **Lista — barra de rolagem** | largura `~3–4 px`, recuada `~3 px` da borda direita | — | `~0,09` | `5 px` | `6 px` |
| **Cursor — altura da barra brilhante** | `10 px` (`y=180..189`) | I3: `36/120=0,30`, I4: `39/140=0,28` | `0,28 – 0,30` | `16 – 17` (ou `22–26` para combinar com fonte `26 px`) | `18 – 20` |
| **Cursor — largura do núcleo (`L>220`)** | `~1 px` | I3: `3 px` (`dx=-1..+1`), I4: `3 px` | `~0,025` | `~1,5 – 2 px` | `~2 px` |

---

## 5. Cores (hex), desfoque, sombra e brilho do cursor

### 5.1 Paleta observada (modo escuro Golden Gate)

> Como o vidro é translúcido, os hex medidos refletem o fundo de cada imagem. Para implementação, use a coluna **Receita recomendada** (tint/alpha sobre o vidro do compositor).

| Superfície / Elemento | Medido em I1 (fundo escuro) | Medido em I2 (azul/roxo) | Medido em V2 (pêssego/marrom) | Receita recomendada (modo escuro) |
|---|---|---|---|---|
| **Pílula — topo (10% alt.)** | `#010101` | `#030204` | `#0F0803` (`a ≈ 0,20`, **α_scrim ≈ 0,80**) | `#000000` com `α = 0,82–0,88` |
| **Pílula — meio (50% alt.)** | `#090909` | `#0E0C13` | `#27150E` | `#000000` com `α = 0,60–0,68` |
| **Pílula — base (90% alt.)** | `#101010` | `#191825` | `#40251A` (`a ≈ 0,41`, **α_scrim ≈ 0,59**) | `#000000` com `α = 0,34–0,46` |
| **Pílula — rim inferior (1 px)** | `#3C3C3C` | `#44444E` | `#5C3F31` (`+20 a +45 L`) | Compositor `rim = 1` + fallback `#FFFFFF` `α = 0,22` |
| **Cartão Menu — preenchimento** | `#171717` / `#202221` | `#353752` | `#502F22` (`a ≈ 0,63`, **α_tint ≈ 0,37**) | Tint `#1E1E22` `α = 0,26–0,34` (mais claro que a pílula!) |
| **Cartão Lista — preenchimento** | — | — | `a ≈ 0,71`, **α_tint ≈ 0,29** | Tint `#1E1E22` `α = 0,24–0,30` |
| **Cartão — rim superior/inferior** | top `#272727`, bot `#4B4D4C` | top `#41404D`, bot `#434357` | `+12 a +20 L` na borda | Compositor `rim = 1` + linha interna sutil `#FFFFFF` `α = 0,14–0,20` |
| **Placeholder `"Busque ou pergunte"`** | `#949494` | `#9C9BA8` | `#DBBDB5` (quente pelo fundo) | `#FFFFFF` `α = 0,58–0,62` |
| **Ícone microfone / modo** | `#929292` | — | `#CDBAA9` (I3), `#CDBFB8` (I4) | `#FFFFFF` `α = 0,56–0,65` |
| **Texto de linha (título)** | `#FFFFFF` | `#FDFDFF` | — | `#FFFFFF` `α = 0,95–1,00` |
| **Texto secundário / atalho (`⌘1`)** | `#616161` | `#75778F` | — | `#FFFFFF` `α = 0,38–0,46` |
| **Divisória horizontal** | — | — | `dL ≈ -11 a -19` (V2 `y=223..225`) | `#FFFFFF` `α = 0,10–0,14` (ou sombra sutil `#000000` `α = 0,18`) |
| **Chip ativo / inativo (grade)** | — | — | ativo `#906151` (translúcido claro sobre fundo), inativo `#E8C2AE` (texto) | ativo `#FFFFFF` `α = 0,18–0,22` + borda `α = 0,14`; texto `#FFFFFF` `α = 0,92` (inativo `α = 0,68`) |
| **Badge `"Add quick keys"`** | — | — | `#A68372` (fundo translúcido claro) | `#FFFFFF` `α = 0,16` (raio pílula), texto `#FFFFFF` `α = 0,78` |
| **Barra de rolagem (thumb)** | — | — | `#744E3C` (`+4 L` vs trilha) | `#FFFFFF` `α = 0,32–0,40` |

*Nota sobre modo claro:* as gravações e imagens anexas **só mostram o modo escuro**. O modo claro precisa de decisão (§9, Pergunta 6).

### 5.2 Desfoque (`σ`) ajustado contra o fundo limpo (`V2/f_0010.png`)

| Região | `σ` ótimo (px do vídeo, `H=35`) | `σ / H_pill` | `σ` projetado em `H=56` | `σ` projetado em `H=64` | Transmitância `a` | RMSE |
|---|---:|---:|---:|---:|---:|---:|
| Cartão Menu (sobre a dobra diagonal) | `4,5 px` | `0,129` | `7,2 px` | `8,2 px` | `0,628` (`α=0,372`) | `8,76` |
| Cartão Lista (faixa centro-direita) | `7,0 px` | `0,200` | `11,2 px` | `12,8 px` | `0,710` (`α=0,290`) | `11,41` |
| Pílula metade superior | `10,0 px` (pouca textura) | — | — | — | `0,200` (`α=0,800`) | `8,41` |
| Pílula metade inferior | `6,0 px` | `0,171` | `9,6 px` | `11,0 px` | `0,414` (`α=0,586`) | `12,35` |

> **Resumo prático:** um `blurSigma` entre **`8` e `12`** no `GlassMaterial` do compositor reproduz fielmente a nitidez vista em V2 (o `blurSigma = 8` atual já está no limite inferior da faixa medida!).

### 5.3 Sombra projetada (`V2` vs `f_0010`)

- **Abaixo da pílula (`x=320..360`):** pico `α = 0,301` em `dy = +2 px`, `α = 0,192` em `dy = +8 px`, `α = 0,090` em `dy = +14 px`, `α = 0,022` em `dy = +20 px`, zera em `dy = +25 px`.
- **À direita do cartão menu (`y=250..280`):** pico `α = 0,185` em `dx = +1 px`, `α = 0,101` em `dx = +6 px`, `α = 0,038` em `dx = +10 px`, zera em `dx = +24 px`.
- **Decaimento compatível com Gaussiana:** `σ_sombra ≈ 9–10 px` (vídeo) ≈ `0,26–0,29 × H_pill` → em `H=56`, `σ ≈ 14–16 px`, offset vertical `+3 a +4 px`, opacidade `#000000` `α ≈ 0,30–0,35` (sombra mais pronunciada abaixo do que nas laterais).

### 5.4 Brilho do cursor (caret glow — medido em I3 e I4)

Medições no lado esquerdo (livre de texto) de **I3** (`H_pill = 120 px`, base `#371F29`, `L=36,8`) e **I4** (`H_pill ≈ 140 px`, base `#403027`, `L=50,8`):

| Distância do centro do cursor | `ΔL` em I3 (1024×279) | `ΔL` em I4 (1024×377) | `%` do brilho adjacente (`d=2`) |
|---:|---:|---:|---:|
| `0 px` (núcleo) | `#FFFFF7` (`L=254,4`) | `#FFFFF8` (`L=254,5`) | — (núcleo 3 px: `#FFFEEB`–`#FFFFF8`) |
| `2 px` | `+133` | `+129` | `100%` |
| `4 px` | `+85` | `+87` | `66%` |
| `5 px` | `+68` | `+71` | `53%` (FWHM/2 ≈ `5 px ≈ 0,042 H_pill`) |
| `8 px` | `+35` | `+35` | `27%` |
| `12 px` | `+13` | `+16` | `11%` |
| `16 px` | `+5` | `+7` | `4%` |
| `20 px` | `+3` | `+2` | `2%` (fim prático) |

- **Perfil vertical acima/abaixo das pontas:** decai na mesma escala (`dy=-2: +55`, `dy=-6: +28`, `dy=-12: +13`, `dy=-20: +2`).
- **Cor do halo:** branco levemente quente (`#FFFCEB` / `#FFF3E4`) com mistura aditiva/`Screen` sobre o fundo escuro, assumindo sutilmente a matiz do papel de parede.
- **Receita de desenho em Skia (`H_pill = 56–64 px`):**
  1. Núcleo: retângulo arredondado `2 px` × `20–24 px`, `#FFFFFF` (`α = 0,98–1,0`).
  2. Halo interno: cópia com `σ ≈ 2,0–2,5 px`, `#FFF8E6` (`α = 0,85`), blend `Screen`/`Plus`.
  3. Halo amplo: cópia com `σ ≈ 4,5–5,5 px`, `#FFF4DC` (`α = 0,45`), blend `Screen`/`Plus`, alcance máximo `~10–12 px` além da barra.

---

## 6. Duração e curva de cada animação

> Todas as curvas foram ajustadas por RMSE contra os quadros medidos em **V2** e **V1**. `Spring(ω0, ζ)` denota oscilador amortecido de 2ª ordem.

| Animação | Fonte e intervalo | Propriedade animada | Duração medida | Amostras `(Δt ms → progresso)` | Melhor ajuste (RMSE) |
|---|---|---|---:|---|---|
| **Abrir pílula** | V2 `f19 → f38` (`0,150–0,308 s`) | Opacidade `0 → 1` (+ assentamento sutil de posição/escala) | **~100–125 ms** | `0→0,00`, `41,6→0,34`, `83,2→1,00`, `124,8→1,00` | `InOutCubic(95 ms)` (**0,004**) / `Spring(ω0=30,5, ζ=0,67)` |
| **Expandir painel (pílula → menu 4 linhas)** | V2 `f143 → f186` (`1,472–1,830 s`) | Opacidade do cartão + altura/desfoque + fade das 4 linhas | **~220–260 ms** (cauda sutil até ~360 ms) | `0→0,00`, `33,3→0,29`, `74,9→0,53`, `116,5→0,78`, `158,1→0,96`, `199,6→0,98` | `OutQuad(220 ms)` (**0,022**) / `OutCubic(295 ms)` (**0,029**) / `Spring(ω0=28,0, ζ=1,09)` |
| **Expandir lista (limpar busca)** | V1 `f468 → f502` (`6,971–7,254 s`) | Altura do cartão (`212 → 460 px` no recorte zoomed) | **~240 ms** | `0→0,00`, `41,6→0,24`, `74,9→0,45`, `116,5→0,67`, `158,1→0,89`, `199,7→0,96`, `241,2→1,00` | **`Spring(ω0=19,0, ζ=0,87)` (0,021)** / `OutQuad(265 ms)` (0,030) |
| **Trocar modo: Menu → Grade de Aplicativos** | V2 `f459 → f520` (`4,101–4,609 s`) | Largura `211→343` **e** altura `86,5→209,5` **juntas** (mesmo `p(t)`!), conteúdo trocado e recortado pelo contorno | **~180–250 ms** (assenta após overshoot em `f480–f493`) | W: `0→0,00`, `41,6→0,56`, `124,8→0,83`, `166,4→0,94`, `174,7→1,015`, `250→1,00` | `OutExpo(380 ms)` / `Exp(τ=54 ms)` (**0,034**) / **`Spring(ω0=20–24, ζ=0,82)`** (overshoot teórico **1,1%** ≈ medido **0,8–1,5%**!) |
| **Trocar modo / "Virar grade": Grade → Lista (Ações)** | V2 `f584 → f613` (`5,141–5,382 s`) | Largura `343→211` **e** altura `209,5→197,5` (morfismo simétrico centralizado, **sem rotação 3D**; conteúdo troca no início e centraliza durante o encolhimento) | **~240 ms** | W: `0→0,00`, `41,6→0,30`, `83,2→0,46`, `124,8→0,86`, `158,0→0,91`, `199,6→0,97`, `241,2→1,00` | `Spring(ω0=20,5, ζ=0,85)` (**0,055**) / `OutQuad(240 ms)` (0,058) |
| **Fechar** | **Não presente nos vídeos** | V1 corta seco para outro papel de parede em `~16,5 s`; V2 termina aberto. | — | — | A definir (§9, Pergunta 5). |

**Observações importantes:**
- Não existe rotação 3D / "flip" de cartão em V2: a passagem `Grade → Lista` é um **morfismo simétrico de largura + altura** mantendo a pílula fixa e centralizada no topo, com troca imediata/crossfade rápido do conteúdo interno.
- Não existe nos vídeos a alternância **`Ctrl+L` Grade ↔ Lista dentro do modo Aplicativos** — apenas a troca `Aplicativos (grade) → Ações (lista)`.
- A pílula **não** muda de largura nem de posição vertical quando o cartão abaixo expande para a grade `1,63×` mais larga.

---

## 7. Comportamento de teclado e mouse

### 7.1 Observado nos vídeos e capturas

- **Teclado/atalhos visíveis:**
  - `⌘1` Aplicativos, `⌘2` Arquivos, `⌘3` Ações, `⌘4` Área de transferência (exibidos no cartão menu em I1, I2 e V2). No Cutefish/Linux correspondem aos atalhos atuais `Ctrl+1` … `Ctrl+4` (`Ctrl+0` volta para Tudo).
  - Seleção de texto dentro da pílula (`"new remind"` em V1 `f_0010`) com destaque claro e limpeza da consulta expandindo o cartão de resultados.
- **Mouse/UI visível:**
  - Ponteiro em V1 sobre o cartão de Ações executando rolagem vertical suave com barra lateral fina à direita (`overlay.cpp` hoje não desenha scrollbar).
  - Na grade de Aplicativos (V2): faixa horizontal de categorias no topo (`Utilities`, `Productivity & Finance`, …) e botão `…` à direita da pílula.
  - Na lista de Ações (V2/V1): seções (`Suggestions`, `Books`, `Clock`, `Maps`, `Messages`, `Calculator`, `Calendar`) com badge `"Add quick keys"` alinhado à direita de cada item.
- **O que permanece idêntico ao comportamento atual do `cutefish-spotlight`:**
  - `Super+Space` / `Alt+Space` abre ou fecha; `Esc` volta um nível (prévia → categoria expandida → remove filtro → fecha) ou fecha; clique fora fecha.
  - Arraste pela área livre da pílula move a janela na sessão; `↑`/`↓`/`←`/`→`, `PageUp`/`PageDown`, `Enter`, `Ctrl+Enter`, `Tab`/`→` (completar sugestão), `Espaço`/`Ctrl+Y` (prévia), `Ctrl+K` (tecla rápida), `Ctrl+R` (abrir pasta), `Ctrl+C` (copiar), `Ctrl+L` (alternar grade/lista no modo Aplicativos), `Ctrl+↓` (expandir seção), roda do mouse.

---

## 8. Critérios de pronto testáveis e Fora do escopo

### 8.1 Critérios de pronto testáveis

1. **Testes existentes intactos:** `test_spotlight` (89 verificações) e `test_native` (127 verificações) compilam com `-Wall -Wextra -Wpedantic -Werror` (no core) e passam em `ctest --test-dir build --output-on-failure` quando executados no estilo padrão atual.
2. **Estilo atual preservado:** sem ativar o modo Golden Gate, as dimensões (`640 × 56`, grade `5 col.`, `530 / 452 px`), cores, animações e protocolo JSON permanecem inalterados.
3. **Geometria Golden Gate (`--headless` + captura PNG):**
   - Pílula e cartão são renderizados como **duas formas distintas separadas por um vão transparente** (`7–9 px` para `H=56–64`, alpha `0` no vão entre as caixas em `--headless`).
   - Pílula mantém largura e `y_top` constantes durante `Menu → Grade` e `Grade → Lista` (deslocamento ≤ `1 px`).
   - Razões medidas nos quadros headless conferem com §4 (tolerância `±2 px`).
4. **Gradiente e brilho do cursor (`--headless` + asserção de pixels):**
   - No modo escuro Golden Gate, a luminância média no topo interno da pílula (`10%`) é estritamente menor que no meio (`50%`), e esta menor que na base (`90%`).
   - Com o campo focado e cursor visível, há halo luminoso simétrico ao redor do caret (queda monotônica até `~10–12 px` para `H=56–64`, sem vazar para fora da pílula).
5. **Curvas e durações das animações (`window->grab(timeNs)` em `--headless`):**
   - Abrir pílula: opacidade `0 → 1` completa em `≤ 140 ms` (em `t=42 ms` entre `0,20` e `0,50`).
   - Expandir painel (menu 4 linhas): completa em `220–280 ms` (em `t=120 ms` progresso `0,60–0,88`).
   - `Menu → Grade`: largura e altura interpolam juntas com erro `|p_W(t) - p_H(t)| ≤ 0,05` e assentamento em `≤ 300 ms` (overshoot ≤ `2%`).
   - `Grade → Lista`: largura e altura retornam simetricamente em `200–280 ms` mantendo o centro horizontal constante (`±1 px`).
6. **Composição real no Wayland (`cutefish-compositor`):**
   - Verificação visual lado a lado sobre papel de parede com borda de alto contraste: desfoque `σ` entre `8` e `12`, refração e `rim` visíveis **tanto na pílula quanto no cartão**, **sem** artefatos opacos ou borrados no vão entre os dois.
   - Rastreamento Wayland confirma `set_glass_material`, `set_glass_lighting`, `set_glass_tint`, `set_glass_rim`, `set_shape` e `set_body_shape`.
7. **Sem regressão de protocolo/teclado:** `Ctrl+1..4`, `Ctrl+0`, `Esc`, `Enter`, `Tab`, `Ctrl+K`, `Ctrl+L`, `Espaço`/`Ctrl+Y` e clique fora funcionam exatamente como antes no modo Golden Gate.

### 8.2 Fora do escopo

- **Motor de busca** (`src/spotlight/engine.*`, ranking, frecency, calculadora, conversões, dicionário, filtros `kind:`/`nome:`/`/`).
- **Indexador e daemon** (`src/spotlight/indexer.*`, `daemon.*`, SQLite FTS5, `inotify`, `plocate`).
- **Estilo atual** (não será removido nem alterado por padrão; toda implementação Golden Gate deve ser isolada/selecionável ou aprovada antes).
- **Reconhecimento de voz / ditado** (o ícone de microfone na captura da Apple é apenas visual/opcional — não entra ditado real).
- **Novos tipos de conteúdo** (contatos, calendário, e-mail interno, Quick Look por plugins, apps de iPhone).
- **Alterações no `cutefish-compositor`** ou no `cutefish-toolkit`.

---

## 9. Perguntas abertas antes de iniciar o código

1. **Largura da pílula:** no Golden Gate real, a pílula é compacta (**`6 : 1`**, ex. `384 × 64` ou `336 × 56`) e a grade abre mais larga (`1,63×`). Prefere:
   - **(a)** Seguir a proporção real (`384 × 64` pílula → `627 × 383` grade), ou
   - **(b)** Manter a largura atual de **`640 px`** na pílula (ex. `640 × 56` ou `640 × 64`) e definir uma largura fixa para a grade (ex. `640` ou `840 px`)?
2. **Como ativar / conviver com o estilo atual:** como "o estilo atual não muda", prefere uma chave em `config.json` (ex.: `"surface_style": "classic" | "golden-gate"`, default `"classic"`), uma flag de CLI (`--style golden-gate`), ou os dois? (Note que hoje `overlay` não lê `config.json`; seria preciso passar o parâmetro via IPC `show`/`toggle`.)
3. **Grade de aplicativos:** manter **5 colunas** (atual) ou mudar para **7 colunas** (V2), e usar as categorias XDG atuais na faixa superior de chips?
4. **Botões novos vistos na referência:** o ícone de **microfone** à direita da pílula e o botão **`…`** (no modo Aplicativos) devem ser omitidos, puramente decorativos, ou `…` deve abrir/alternar grade↔lista (`Ctrl+L`)? E o badge **`"Add quick keys"`** deve aparecer em toda linha do modo Ações (ou só no hover/foco)?
5. **Animação de fechar e alternar `Ctrl+L`:** como os vídeos não mostram fechamento nem `Ctrl+L` dentro de Aplicativos, podemos usar o inverso rápido da abertura (`~100–120 ms` fade-out) e o mesmo morfismo simétrico (`~240 ms`) em `Ctrl+L`?
6. **Modo claro e cursor brilhante:** os vídeos/imagens só mostram **modo escuro**. No modo claro, quer manter o vidro claro translúcido (sem vinheta preta) com cursor escuro normal (ou brilho sutil azul/dourado)? E no modo escuro, o halo do cursor fica sempre ativo enquanto focado ou só quando o campo está vazio?
7. **Separação física pílula ↔ cartão no compositor:** aceita testar primeiro **1 janela** com `Path` de 2 subpaths em `setBackgroundBlurShape` e, se o `cutefish-compositor` não renderizar bem o `rim`/vinheta separados (ou exigir `blurSigma` diferente entre pílula e cartão), partir para **2 janelas/subsurfaces**?
