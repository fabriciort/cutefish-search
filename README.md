# Cutefish Spotlight

Busca flutuante para **CutefishOS 1.0** e **Debian 13 (Trixie)** no Wayland, inspirada no
Spotlight do macOS 26. É um aplicativo nativo em **C++20** sobre o `cutefish-toolkit` (Skia),
sem Qt, PyQt ou Python em tempo de execução.

![Busca com filtros contextuais](docs/filtros-3.4.0.png)

## Sumário

- [Destaques](#destaques)
- [Instalação](#instalação)
- [Como usar](#como-usar)
- [Comandos](#comandos)
- [Configuração](#configuração)
- [Como funciona](#como-funciona)
- [Compilar, testar e empacotar](#compilar-testar-e-empacotar)
- [Desempenho e tamanho](#desempenho-e-tamanho)
- [Limitações](#limitações)
- [Documentação](#documentação)

## Destaques

- **Abertura instantânea** com pílula compacta que se expande em grade.
- **Aplicativos** XDG, Flatpak, Snap e pacotes `.app` do Reef.
- **Arquivos** com índice SQLite FTS5, busca por nome e conteúdo, e atualização por `inotify`.
- **Ações do sistema** (reindexar, limpar histórico local, bloquear, desligar) e **histórico de
  área de transferência** do compositor.
- **Calculadora, conversões de unidades, dicionário e pesquisa na web** na mesma busca.
- **Filtros contextuais**, prévia de arquivos e **teclas rápidas** para ações.
- **Aprendizado local** de uso e recência; o índice não sai da máquina. Dicionário online e
  pesquisa web só são usados quando você pede.
- Núcleo próprio em C++, com índice, IPC e daemon independentes do overlay.

## Instalação

Requisitos: CutefishOS 1.0 ou Debian 13 em Wayland, com `cutefish-compositor`,
`cutefish-core` e `cutefish-toolkit` instalados.

```bash
sudo apt install ./cutefish-spotlight_3.5.0_amd64.deb
```

Se você compilou o projeto, o pacote está em `dist/cutefish-spotlight_3.5.0_amd64.deb`.

O atalho **Super+Space** é registrado ao iniciar a sessão; se já estiver em uso, o aplicativo
tenta **Alt+Space**. Para ativar sem encerrar a sessão:

```bash
cutefish-spotlight --bind
cutefish-spotlight --toggle
```

> No modo **Command** do Cutefish, o Meta lógico pode corresponder ao Alt físico. Se quiser a
> tecla Super física, ajuste o atalho do Spotlight nas configurações de teclado.

Na primeira abertura o processo residente é iniciado automaticamente e o terminal é liberado.
Se algo falhar, o log fica em `$XDG_RUNTIME_DIR/cutefish-spotlight-ui.log`.

## Como usar

### Abrir, fechar e mover

- `Super+Space` abre ou fecha; `Esc`, clique fora ou o mesmo atalho também fecham.
- A pílula fica no alto da tela. Passe o ponteiro para revelar os botões de modo.
- Arraste pela lupa ou pelo campo vazio para mover. A posição é lembrada durante a sessão.
- `cutefish-spotlight --reset-position` volta ao alto da tela principal.

### Modos

| Atalho | Modo |
|---|---|
| `Ctrl+1` | Aplicativos |
| `Ctrl+2` | Arquivos |
| `Ctrl+3` | Ações |
| `Ctrl+4` | Área de transferência |
| `Ctrl+0` | Busca geral (Tudo) |

No modo Aplicativos, a grade tem cinco colunas e organiza por categoria XDG. Use as setas,
`Page Up`/`Page Down` ou a roda do mouse. `Ctrl+L` alterna grade/lista, e `Ctrl+↓` expande uma
seção com mais de cinco itens.

### Buscar e abrir

- Digite para buscar; `↑`/`↓` navegam, `Enter` abre o item selecionado.
- `Ctrl+Enter` abre a pasta que contém o arquivo.
- `Tab` ou `→` aceita a sugestão em cinza claro.
- Ações destrutivas (desligar, reiniciar, esvaziar lixeira, limpar histórico local) pedem um
  segundo `Enter`.
- Segure `Ctrl` ou `Super` para ver o caminho completo de um arquivo na lista.

### Filtros

- Digite `/` e escolha um tipo com `Enter`.
- Ou use `kind:pdf contrato`, `tipo:imagens viagem`, `kind:folders`, `kind:audio`,
  `kind:movies`, `kind:text`, `kind:apps` e `nome:relatório`.
- Na busca geral, os filtros abaixo do campo acompanham os resultados (PDF, Imagens, Ajustes,
  Pastas e outras fontes). Escolha **Tudo** ou `Esc` para removê-los sem apagar a consulta.

### Prévia

- `Ctrl+Y` no primeiro resultado ou `Espaço` depois de navegar com as setas.
- `↑`/`↓` trocam o item da prévia; `Esc` volta à lista.
- Imagens compatíveis, trechos de texto e metadados aparecem sem abrir outro aplicativo.
- `Ctrl+R` abre a pasta do arquivo; `Ctrl+C` copia o resultado quando não há texto selecionado.

### Calculadora, conversões e dicionário

- `12 * 12`, `(250 * 2) + sqrt(144)`, `15% de 200`.
- `100 km to miles`, `30 c em f`, `2 gb para mb`.
- `define palavra`, `definir palavra` ou `significado palavra`.
- `Enter` copia o resultado da calculadora ou da conversão.

### Área de transferência

O modo Histórico lê o clipboard do próprio Cutefish, sem criar uma cópia paralela. `Enter`
copia o item selecionado. Em sessões sem esse histórico, o modo fica vazio.

### Consultas recentes e teclas rápidas

- Com o campo vazio, `↑` recupera a última consulta; `↑`/`↓` percorrem até 20 consultas da
  sessão (exceto no modo Histórico).
- Selecione uma ação e pressione `Ctrl+K` para criar uma tecla rápida de uma a oito letras.
  Confirme com `Enter`; salve em branco para remover.
- Exemplo: atribua `em` a **Enviar e-mail** e busque `em ana@example.org`. Preencha assunto e
  mensagem com `Tab` ou `Enter`; o cliente padrão abre um rascunho para revisão.

## Comandos

| Comando | O que faz |
|---|---|
| `cutefish-spotlight --toggle` | Abre ou fecha a janela (inicia o residente se preciso) |
| `cutefish-spotlight --close` | Fecha sem reabrir |
| `cutefish-spotlight --reset-position` | Volta a pílula ao alto da tela principal |
| `cutefish-spotlight --bind` | Registra o atalho global no compositor |
| `cutefish-spotlight --unbind` | Remove o atalho global |
| `cutefish-spotlight --status` | Mostra o estado do índice |
| `cutefish-spotlight --reindex` | Reindexa os arquivos agora |
| `cutefish-spotlight --background` | Mantém o processo residente (autostart/systemd) |
| `cutefish-spotlight 'spotlight://search?q=nota&mode=files'` | Abre já com a busca e o modo |

`cutefish-spotlightd --once` executa uma indexação completa e encerra; sem `--once`, o daemon
fica em segundo plano pelo serviço de usuário `cutefish-spotlightd.service`.

## Configuração

| Caminho | Conteúdo |
|---|---|
| `~/.config/cutefish-spotlight/config.json` | Preferências e pastas indexadas |
| `~/.config/cutefish-spotlight/actions.json` | Ações personalizadas |
| `~/.local/share/cutefish-spotlight/index.db` | Índice de arquivos (SQLite FTS5) |
| `~/.local/share/cutefish-spotlight/state.db` | Uso, recência e teclas rápidas |
| `~/.local/share/cutefish-spotlight/clipboard.db` | Histórico próprio de clipboard |
| `$XDG_RUNTIME_DIR/cutefish-spotlight-ui.sock` | Comunicação com o processo residente |

O `config.json` é opcional: sem ele, os padrões abaixo são usados. A ação
**Preferências do Spotlight** cria o arquivo com todos os campos. As principais chaves:

| Chave | Padrão | Para que serve |
|---|---|---|
| `indexed_dirs` | `["/home/<usuário>"]` | Pastas indexadas (caminhos absolutos) |
| `excluded_dirs` | `.git`, `node_modules`, … | Nomes ou trechos de pastas ignoradas |
| `excluded_paths` | `[]` | Caminhos (e subpastas) ignorados; aceita `~` |
| `excluded_extensions` | `.o`, `.log`, … | Extensões ignoradas |
| `index_hidden_files` | `false` | Inclui arquivos e pastas ocultos |
| `index_file_contents` | `true` | Indexa o conteúdo de arquivos de texto |
| `max_content_file_kb` | `256` | Tamanho máximo lido por arquivo |
| `max_indexed_files` | `120000` | Teto de entradas no índice |
| `enable_plocate_fallback` | `true` | Usa `plocate` quando disponível |
| `enable_clipboard_history` | `true` | Ativa o modo Histórico |
| `max_clipboard_items` | `200` | Itens mantidos no histórico próprio |
| `enable_web_search` | `true` | Oferece pesquisa na web |
| `web_search_url` | DuckDuckGo | URL com `{query}` no lugar do termo |
| `enable_dictionary_online` | `true` | Consulta o dicionário online |
| `enable_reef_apps` | `true` | Descobre pacotes `.app` do Reef |
| `max_results_per_category` | `6` | Limite de resultados por categoria |

Listas substituem o padrão inteiro: inclua os itens que quiser manter. Depois de alterar o
índice, rode `cutefish-spotlight --reindex`. Para recarregar as demais preferências, reinicie o
processo residente (encerrando a sessão ou com
`pkill -f "cutefish-spotlight --background"` e depois `cutefish-spotlight --toggle`).

Ações personalizadas ficam em `actions.json`; o `command` é executado pelo shell:

```json
[
  {
    "name": "Abrir projeto",
    "description": "Abre a pasta do projeto no editor",
    "command": "code /home/usuario/Projetos/meu-app",
    "keywords": ["projeto", "editor"],
    "icon": "utilities-terminal"
  }
]
```

Elas aparecem na busca em até 30 segundos, sem reiniciar o residente.

## Como funciona

```text
atalho / CLI ──IPC (AF_UNIX, JSON)──> cutefish-spotlight (residente)
                                             │
                                             ├── overlay (janela Wayland)
                                             ├── índice SQLite FTS5
                                             └── cutefish-spotlightd (inotify + reindexação)
```

| Componente | Responsabilidade |
|---|---|
| `cutefish-spotlight` | CLI e processo residente: busca, ranking, ativação e IPC |
| `overlay` | Desenha a pílula, a grade e a prévia; não contém lógica de busca |
| `cutefish-spotlightd` | Índice, `inotify` e plocate; serviço `systemd --user` |
| Compositor | Atalho global (`org.cutefish.Shortcuts1`) e histórico de clipboard |
| SQLite | Índice FTS5, estado de uso e histórico próprio de clipboard |

O overlay e o residente conversam por linhas JSON. O daemon atualiza o índice de forma
incremental e faz uma reindexação completa a cada 30 minutos para cobrir eventos perdidos.

## Compilar, testar e empacotar

Com o repositório do Cutefish habilitado, instale as dependências de compilação:

```bash
sudo apt install cutefish-toolkit cmake g++ pkg-config libsqlite3-dev liblzma-dev
```

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/build_deb
```

| Saída | O que é |
|---|---|
| `build/overlay` | Janela Wayland do toolkit |
| `build/cutefish-spotlight` | CLI e processo residente |
| `build/cutefish-spotlightd` | Daemon de indexação |
| `build/test_spotlight` | Testes de cálculo, configuração, índice, motor, filtros, atalhos e IPC |
| `build/test_native` | Testes de clipboard, `inotify` e protocolo do overlay |
| `dist/cutefish-spotlight_3.5.0_amd64.deb` | Pacote pronto para instalar |

O build e os testes não usam Python. As suítes são `test_spotlight` (89 verificações) e
`test_native` (127 verificações); a segunda abre o overlay real em `--headless` e pode ser
apontada com `SPOTLIGHT_OVERLAY`. O empacotador é `tools/build_deb.cpp`, compilado junto com o
projeto.

## Desempenho e tamanho

Medições na mesma máquina, com o mesmo SQLite, 2.100 entradas no índice, 37 aplicativos e
1.000 consultas mistas (melhor de três execuções):

| Carga | Python 3.13 | C++20 (`-O3`) | Ganho |
|---|---:|---:|---:|
| Startup da CLI | 193 ms | 3,5 ms | **55×** |
| Inicialização fria do motor | 54 ms | 13 ms | **4,1×** |
| Calculadora (20 mil expressões) | 0,31 s | 0,06 s | **4,8×** |
| Busca no índice (1.000 consultas) | 2,86 s | 2,79 s | **1,02×** |
| Busca completa do motor (1.000) | 4,03 s | 3,50 s | **1,2×** |
| Memória de pico na busca | 101 MB | 12 MB | **8,7× menos** |

O ganho grande está no que roda em CPU: inicialização, cálculo, pontuação e uso de memória. A
busca em si muda pouco porque o gargalo já era o SQLite/FTS5, que é código nativo nas duas
versões. O pacote `.deb` cresceu de ~75 KiB para ~445 KiB porque trocou 119 KB de Python por
dois binários compilados — mas deixou de depender do interpretador Python.

Detalhes, metodologia e a comparação completa em [docs/desempenho.md](docs/desempenho.md).

## Limitações

- Pacote `amd64`; requer o `cutefish-toolkit` 1.0 e sessão Wayland.
- Só arquivos de texto até 256 kB têm o conteúdo indexado; PDFs e binários entram pelo nome.
- A prévia é interna: não há plugins de Quick Look nem renderização de PDF.
- O modo Histórico depende do histórico do compositor Cutefish.
- A posição da janela volta ao padrão quando o processo residente reinicia.
- O ponteiro só revela os botões sobre a superfície Wayland da janela.
- Pesquisa na web abre o navegador padrão; o dicionário online precisa de rede.
- Sem contatos, calendário, e-mail interno ou busca em nuvem.

## Documentação

- [Paridade com o Spotlight do macOS 26](docs/paridade.md) — comportamento esperado, origem do
  projeto e roteiro de validação.
- [Migração de Python para C++20](docs/migracao-cpp.md) — decisões, desvios e provas de
  equivalência.
- [Desempenho e tamanho](docs/desempenho.md) — metodologia e resultados completos.

## Origem

O `Spotlight.app` da Apple não funciona no Linux: o binário depende de dezenas de frameworks
privados e centenas de símbolos que não existem no Cutefish. Em vez de emular o bundle, este
projeto reimplementa a experiência com ferramentas nativas. O inventário e os detalhes estão em
[docs/paridade.md](docs/paridade.md#por-que-o-spotlightapp-da-apple-não-roda-pelo-reef).
