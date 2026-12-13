# Cutefish Spotlight (`cutefish-spotlight`)

Busca flutuante para **Debian 13 (Trixie)** e **CutefishOS 1.0 (Wayland)**, com o visual e o
comportamento do Spotlight do macOS 26. A janela é um executável nativo em **C++20 sobre o
`cutefish-toolkit` (Skia)**. Não usa PyQt nem Qt.

## Por que o `Spotlight.app` não roda pelo Reef

O `reef --list-missing=json` do próprio `cutefish-reef` sobre o bundle 181.4.6, executado em um
Debian 13 amd64:

| Medida | Valor |
|---|---|
| Bibliotecas ausentes | 34 (29 só no executável principal) |
| Símbolos fortes não resolvidos | 805 (706 só no executável principal) |
| Símbolos de `SpotlightUIShared` | 299 |
| Outros frameworks privados ausentes | `Spotlight`, `SpotlightServices`, `SpotlightUIServices`, `SearchFoundation`, `SearchUI`, `CoreParsec`, `BiomeStreams`, `BiomeLibrary`, `WorkflowUICore`, `WorkflowUIServices`, `ToolKit`, `IconServices`, `SiriFoundation` |

Pelos nomes das bibliotecas, boa parte desses símbolos é a própria interface e o motor de
consulta. Ao iniciar o bundle pelo Reef, com e sem `--stub-missing`, o processo fica parado em
`epoll_wait` por 5 segundos, sem escrever nada no log. A captura de tela não estava disponível
nesse ambiente de teste, então não está confirmado se alguma janela chega a aparecer.

## O que cada parte faz

| Papel no macOS | Neste pacote |
|---|---|
| Janela, campos e lista (AppKit, SwiftUI, SearchUI) | `src/overlay.cpp` → `/usr/lib/cutefish-spotlight/overlay` |
| `mds` / `mdworker` | `cutefish-spotlightd` (`systemd --user`): índice SQLite FTS5, `inotify`, `plocate` |
| LaunchServices | Aplicativos `.desktop` (XDG, Flatpak, Snap) e pacotes `.app` do Reef |
| Atalho global (Carbon) | Serviço `org.cutefish.Shortcuts1` do `cutefish-compositor` |
| Histórico de clipboard | Histórico do próprio `cutefish-compositor`, lido no lugar |

- **Efeito de vidro**: `cutefish_surface_blur_v1` (`set`, `set_shape`, `set_glass`,
  `set_glass_material`, `set_glass_tint`) com o formato da pílula e dos quatro botões.
- **Janela flutuante**: `cutefish_window_hints_v1` (`set_skip_taskbar`, `set_level`,
  `set_resize_anchor`, `set_body_shape`).
- **Abertura**: só a pílula, no alto da tela. Mova o ponteiro sobre ela para revelar os botões.
  Arraste pela lupa ou pelo campo vazio. A posição é lembrada entre aberturas na sessão.
  `Esc`, clique fora ou o mesmo atalho fecham a janela.
- **Modos**: os quatro botões se separam da extremidade direita sem aumentar a largura.
  Passe sobre eles para ver o nome e o atalho (`Ctrl+1`…`Ctrl+4`): Aplicativos, Arquivos,
  Ações e Área de transferência. `Ctrl+0`, clique no ícone do modo ou `Backspace` no
  campo vazio volta à busca geral.
- **Aplicativos**: grade de cinco colunas. Navegue com as setas, `Page Up`/`Page Down`
  ou a roda do mouse. `Enter` abre o aplicativo selecionado. Digitar filtra em lista.
  Com a busca vazia, `Ctrl+L` ou o botão no canto direito alterna entre grade e lista.
  A grade organiza aplicativos por categoria XDG. Use **Mostrar Tudo** ou `Ctrl+↓`
  para expandir uma seção com mais de cinco itens; `Esc` volta à grade.
- **Sugestões locais**: a classificação considera frequência, recência e o período de
  uso (blocos de seis horas). O processo também considera os três últimos tipos de
  arquivo abertos pelo Spotlight e a escolha anterior na mesma consulta. Esses dois
  sinais ficam apenas em memória. Atalhos de ações e conteúdo copiado não são aprendidos.
- **Completar inline**: `Tab` ou `→` aceita a sugestão em cinza claro.
- **Resultados em uma coluna**: ↑/↓ ou roda do mouse, `Enter` abre, `Ctrl+Enter` mostra o arquivo
  na pasta, ações destrutivas pedem um segundo `Enter`.
- **Calculadora e conversor**: `Enter` copia o resultado.
- **Filtros**: digite `/` e escolha um tipo com `Enter`, ou use `kind:pdf contrato`,
  `tipo:imagens viagem`, `kind:folders`, `kind:audio`, `kind:movies`, `kind:text`,
  `kind:apps` e `nome:relatório`. Na busca geral, os filtros abaixo do campo seguem
  os resultados: PDF, Imagens, Ajustes, Pastas e outras fontes. Escolha **Tudo** ou
  `Esc` para desfazer o filtro sem apagar a consulta. Os tipos de arquivo usam o índice local.
- **Prévia**: `Ctrl+Y` no primeiro resultado ou `Espaço` depois de navegar com as
  setas. Use ↑/↓ para mudar de item e `Esc` para voltar. Imagens compatíveis,
  trechos de texto e dados do arquivo aparecem sem abrir o aplicativo externo.
  Segure `Ctrl` ou `Super` para ver o caminho na lista. `Ctrl+R` abre a pasta;
  `Ctrl+C` copia o resultado quando não há texto selecionado.
- **Consultas recentes**: ↑ no campo vazio recupera a última consulta; ↑/↓ percorrem
  até 20 consultas em memória no processo residente, exceto no modo Histórico.
- **Teclas rápidas**: selecione uma ação e pressione `Ctrl+K`. Digite de uma a oito
  letras e confirme com `Enter`. Salve em branco para remover. Por exemplo, atribua
  `em` a **Enviar e-mail** e procure `em ana@example.org`. Preencha assunto e
  mensagem com `Tab` ou `Enter`. O cliente padrão abre um rascunho para revisão.

[Comparação com o Spotlight do macOS 26 e roteiro de validação](docs/paridade.md)
[Migração de Python para C++20: decisões e provas de equivalência](docs/migracao-cpp.md)

## Instalar

```bash
sudo apt install ./cutefish-spotlight_3.4.0_amd64.deb
```

O atalho **Super+Space** (ou **Alt+Space**, se o primeiro já estiver em uso) é registrado quando a
sessão começa. Para usar já na sessão atual, encerre a versão anterior, se ainda estiver aberta, e rode:

```bash
cutefish-spotlight --bind
cutefish-spotlight --toggle
```

Se preferir configurar o atalho manualmente, use `/usr/bin/cutefish-spotlight --toggle`.
No modo **Command** do Cutefish, o compositor troca Alt esquerdo e Super esquerdo em
teclados de PC. Nesse caso, o `Meta+Space` registrado corresponde a **Alt esquerdo+Espaço**.
Para usar a tecla física Super, edite o atalho Spotlight nas configurações do teclado
e pressione a combinação desejada.
O comando inicia o processo residente se necessário e libera o terminal. `--background`
é para o autostart. O log da inicialização pelo atalho fica em `$XDG_RUNTIME_DIR/cutefish-spotlight-ui.log`.

### Comandos

```bash
cutefish-spotlight --toggle      # abre ou fecha
cutefish-spotlight --close       # fecha sem reabrir
cutefish-spotlight --reset-position  # reabre no alto da tela principal
cutefish-spotlight --bind        # registra o atalho no compositor
cutefish-spotlight --unbind      # remove o atalho
cutefish-spotlight --status      # estado do índice
cutefish-spotlight --reindex     # reindexa agora
```

### Compilar o executável

No Debian 13, com `cutefish-toolkit`, `cmake`, `pkg-config`, `libsqlite3-dev` e
`liblzma-dev` instalados:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/build_deb
```

O empacotador é `tools/build_deb.cpp`, compilado junto com o projeto: grava
`dist/cutefish-spotlight_3.4.0_amd64.deb` a partir de `build/overlay`,
`build/cutefish-spotlight` e `build/cutefish-spotlightd`, sem depender de Python.

### Testes

```bash
ctest --test-dir build --output-on-failure
```

São duas suítes em C++, a mesma cobertura antes escrita em `unittest`:
`test_spotlight` (cálculo, configuração, índice, motor, filtros, atalhos, IPC) e
`test_native` (quadros MIME do clipboard, `inotify` e o protocolo do overlay).
Os testes de `inotify` e do overlay só rodam no Linux; o segundo usa o
`build/overlay` gerado pelo CMake e pode ser apontado com `SPOTLIGHT_OVERLAY`.

## Limitações

- O Wayland informa o movimento do cursor sobre a janela, não sobre todo o desktop.
  A posição volta ao padrão quando o processo residente reinicia.
- Na fatia x86_64 do Spotlight 181.4.6, `heightCollapsed` (0x100093360) seleciona
  56 ou 52 pontos conforme `isSpotlightPlusEnabled`. `mouseDragged:` (0x1000132c6)
  chama `saveWindowPosition`, e `setLastWindowPosition:` (0x100015c46) grava
  `lastWindowPosition` em `NSUserDefaults`. A implementação Linux usa a restauração
  de janelas do compositor. As curvas de animação foram ajustadas por aproximação.

- O pacote é `amd64` e depende das bibliotecas do `cutefish-toolkit` 1.0.
- O histórico da área de transferência é o do Cutefish. Em sessões sem esse histórico, o modo
  Área de transferência fica vazio.
- A indexação de conteúdo lê apenas arquivos de texto de até 256 kB.
