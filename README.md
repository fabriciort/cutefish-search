# Cutefish Spotlight (`cutefish-spotlight`)

Adaptação nativa para **Debian 13 (Trixie)** e **CutefishOS 1.0 (Wayland / X11)** inspirada na arquitetura e experiência do **Spotlight do macOS 26**, construída a partir da análise do `Spotlight.app` com o **REA (Reverse Engineer Anything)**.

## Mapeamento Arquitetural (macOS → Debian 13 / CutefishOS 1.0)

| Subsistema no macOS (`Spotlight.app`) | Equivalente nativo neste pacote `.deb` |
|---|---|
| `SpotlightServices` + `mds`/`mdworker` | `cutefish-spotlightd` (`systemd --user`) com índice **SQLite FTS5**, monitoramento em tempo real via **`inotify` do kernel Linux** (`libc.so.6`), arquivos recentes XDG (`recently-used.xbel`) e fallback `plocate` |
| `SpotlightUIServices` / `SearchUI` / `SwiftUI` | `cutefish-spotlight` — overlay flutuante em **PyQt6** com **Liquid Glass nativo do Cutefish 1.0** via protocolo Wayland **`cutefish_surface_blur_v1`** (`set` + `set_glass` + `set_glass_material` + `set_glass_tint`) e **`cutefish_window_hints_v1`** (`set_skip_taskbar`, `set_level=above_dock`, `set_resize_anchor=center`), além de 5 modos (`Tudo`, `Apps` em Lista/Grade, `Arquivos`, `Ações`, `Clipboard`) e pré-visualização |
| `LaunchServices` / `IconServices` | Descoberta de aplicativos FreeDesktop `.desktop` (sistema, usuário, **Flatpak**, **Snap**) **+ apps macOS instalados via Reef** (`~/Applications`, `/Applications`, `/opt/reef/Applications`) |
| `QuickLook` | Pré-visualização integrada de imagens, trechos de texto/código, metadados de arquivo, detalhes de aplicativo e cartões grandes de cálculos/conversões |
| `AppIntents` / `WorkflowUICore` | Ações do sistema (Bloquear, Suspender, Reiniciar, Desligar, Screenshot, Terminal, Configurações, Mudo PipeWire/PulseAudio, Esvaziar Lixeira, Reindexar) + *Quick Keys* customizadas em `~/.config/cutefish-spotlight/actions.json` |
| Clipboard Search (`pboard`) | Histórico pesquisável da área de transferência via `wl-paste` (Wayland), `xclip`/`xsel` (X11) e `QClipboard` |
| `Carbon` Hotkey (`⌘Space`) + `spotlight://` | IPC instantâneo via Unix socket (`cutefish-spotlight --toggle` em <20 ms) + handler `x-scheme-handler/spotlight` |

## Instalação no CutefishOS 1.0 / Debian 13 (Trixie)

Copie o arquivo `dist/cutefish-spotlight_2.0.0_all.deb` para sua máquina Linux e instale com `apt` (para resolver automaticamente `python3-pyqt6`, `xdg-utils`, `wl-clipboard`, `plocate`, etc.):

```bash
sudo apt update
sudo apt install ./cutefish-spotlight_2.0.0_all.deb
```

### Atalho Global (`Super+Space` ou `Alt+Space`) no CutefishOS 1.0
Como o Cutefish 1.0 usa compositor Wayland (`cutefish-compositor`), configure o atalho global em **Configurações → Teclado → Atalhos** apontando para:

```bash
cutefish-spotlight --toggle
```

### Comandos úteis
```bash
cutefish-spotlight --toggle                  # Abre/fecha instantaneamente via socket
cutefish-spotlight --status                  # Mostra status do daemon, UI e total de arquivos indexados
cutefish-spotlight --reindex                 # Força reindexação imediata
xdg-open "spotlight://search?q=pdf&mode=files"  # Invocação via URI spotlight://
```

### Atalhos dentro da janela do Spotlight
- `Ctrl+0`: Tudo | `Ctrl+1`: Apps (com botão Lista/Grade) | `Ctrl+2`: Arquivos | `Ctrl+3`: Ações | `Ctrl+4`: Clipboard
- `Enter`: Abrir / Executar / Copiar resultado
- `Ctrl+Enter`: Mostrar pasta no gerenciador de arquivos
- `Alt+↑` / `Alt+↓`: Navegar pelo histórico de buscas
- `Ctrl+,`: Abrir Preferências e Privacidade
- `Esc`: Limpar busca ou fechar janela
