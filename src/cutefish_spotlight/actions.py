"""System actions & user Quick Keys (Linux/CutefishOS equivalent to Spotlight Actions/Shortcuts)."""

from __future__ import annotations

import shutil
import subprocess
from dataclasses import dataclass, field
from pathlib import Path

from .config import load_custom_actions


@dataclass
class ActionItem:
    action_id: str
    name: str
    description: str
    keywords: list[str] = field(default_factory=list)
    icon: str = "system-run"
    command: list[str] | str = ""
    shell: bool = False
    internal: str = ""  # internal Spotlight action key (e.g. "reindex", "clear_clipboard", "open_settings")


def _first_available(*candidates: tuple[str, list[str]]) -> list[str]:
    for binary, argv in candidates:
        if shutil.which(binary):
            return argv
    return candidates[-1][1]


def get_actions() -> list[ActionItem]:
    actions = [
        ActionItem(
            action_id="action:mail", name="Enviar e-mail",
            description="Preparar mensagem no aplicativo de e-mail",
            keywords=["email", "mail", "mensagem", "enviar"], icon="mail-message-new",
            internal="compose_mail",
        ),
        ActionItem(
            action_id="action:reindex",
            name="Reindexar Arquivos do Spotlight",
            description="Atualiza imediatamente o índice SQLite FTS5 de arquivos e pastas",
            keywords=["reindex", "index", "atualizar", "spotlight", "arquivos"],
            icon="view-refresh",
            internal="reindex",
        ),
        ActionItem(
            action_id="action:settings",
            name="Preferências do Spotlight",
            description="Configurar pastas indexadas, privacidade, tema e histórico de clipboard",
            keywords=["settings", "preferencias", "config", "privacidade", "spotlight"],
            icon="preferences-system",
            internal="open_settings",
        ),
        ActionItem(
            action_id="action:clear_clipboard",
            name="Limpar histórico antigo do Spotlight",
            description="Apaga o banco local anterior à versão 3. O Cutefish gerencia o histórico atual.",
            keywords=["clipboard", "limpar", "clear", "transferencia", "privacidade"],
            icon="edit-clear",
            internal="clear_clipboard",
        ),
        ActionItem(
            action_id="action:terminal",
            name="Abrir Terminal",
            description="Inicia o emulador de terminal do Cutefish / Debian",
            keywords=["terminal", "shell", "console", "bash", "zsh", "cmd"],
            icon="utilities-terminal",
            command=_first_available(
                ("cutefish-terminal", ["cutefish-terminal"]),
                ("x-terminal-emulator", ["x-terminal-emulator"]),
                ("konsole", ["konsole"]),
                ("gnome-terminal", ["gnome-terminal"]),
                ("xterm", ["xterm"]),
            ),
        ),
        ActionItem(
            action_id="action:files",
            name="Abrir Gerenciador de Arquivos (Home)",
            description="Abre sua pasta pessoal no gerenciador de arquivos",
            keywords=["finder", "files", "arquivos", "home", "pasta", "cutefish-filemanager"],
            icon="system-file-manager",
            command=["xdg-open", str(Path.home())],
        ),
        ActionItem(
            action_id="action:system_settings",
            name="Configurações do Sistema",
            description="Abre o painel de configurações do CutefishOS / Debian",
            keywords=["system settings", "ajustes", "configuracoes", "sistema", "preferencias"],
            icon="preferences-system",
            command=_first_available(
                ("cutefish-settings", ["cutefish-settings"]),
                ("systemsettings", ["systemsettings"]),
                ("gnome-control-center", ["gnome-control-center"]),
                ("xdg-open", ["xdg-open", "settings://"]),
            ),
        ),
        ActionItem(
            action_id="action:screenshot",
            name="Capturar Tela (Screenshot)",
            description="Tira uma captura de tela usando a ferramenta do sistema",
            keywords=["screenshot", "print", "captura", "tela", "grim", "spectacle"],
            icon="applets-screenshooter",
            command=_first_available(
                ("cutefish-screenshot", ["cutefish-screenshot"]),
                ("spectacle", ["spectacle"]),
                ("grim", ["sh", "-c", 'grim "$HOME/Pictures/screenshot-$(date +%Y%m%d-%H%M%S).png"']),
                ("gnome-screenshot", ["gnome-screenshot", "-i"]),
                ("xfce4-screenshooter", ["xfce4-screenshooter"]),
            ),
        ),
        ActionItem(
            action_id="action:volume_mute",
            name="Silenciar / Ativar Áudio",
            description="Alterna o mudo da saída de áudio padrão (PipeWire / PulseAudio)",
            keywords=["mute", "mudo", "audio", "som", "volume", "silenciar"],
            icon="audio-volume-muted",
            command=_first_available(
                ("wpctl", ["wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"]),
                ("pactl", ["pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle"]),
                ("amixer", ["amixer", "set", "Master", "toggle"]),
            ),
        ),
        ActionItem(
            action_id="action:empty_trash",
            name="Esvaziar Lixeira",
            description="Remove arquivos da lixeira do usuário (XDG Trash)",
            keywords=["trash", "lixeira", "esvaziar", "empty", "apagar"],
            icon="user-trash",
            command=_first_available(
                ("gio", ["gio", "trash", "--empty"]),
                ("rm", ["sh", "-c", 'rm -rf "$HOME/.local/share/Trash/files/"* "$HOME/.local/share/Trash/info/"*']),
            ),
        ),
        ActionItem(
            action_id="action:lock",
            name="Bloquear Tela",
            description="Bloqueia a sessão atual do usuário via logind / Cutefish",
            keywords=["lock", "bloquear", "tela", "screen", "trancar"],
            icon="system-lock-screen",
            command=_first_available(
                ("cutefish-screenlocker", ["cutefish-screenlocker"]),
                ("loginctl", ["loginctl", "lock-session"]),
            ),
        ),
        ActionItem(
            action_id="action:sleep",
            name="Suspender Computador",
            description="Coloca o sistema em modo de suspensão (systemctl suspend)",
            keywords=["sleep", "suspender", "suspend", "dormir"],
            icon="system-suspend",
            command=["systemctl", "suspend"],
        ),
        ActionItem(
            action_id="action:reboot",
            name="Reiniciar Computador",
            description="Reinicia o Debian 13 / CutefishOS com segurança",
            keywords=["reboot", "restart", "reiniciar"],
            icon="system-reboot",
            command=["systemctl", "reboot"],
        ),
        ActionItem(
            action_id="action:shutdown",
            name="Desligar Computador",
            description="Desliga o sistema com segurança (systemctl poweroff)",
            keywords=["shutdown", "poweroff", "desligar"],
            icon="system-shutdown",
            command=["systemctl", "poweroff"],
        ),
    ]

    # Load user custom Quick Keys (~/.config/cutefish-spotlight/actions.json)
    for idx, custom in enumerate(load_custom_actions()):
        actions.append(
            ActionItem(
                action_id=f"custom:{idx}:{custom['name']}",
                name=str(custom["name"]),
                description=str(custom.get("description") or custom["command"]),
                keywords=[str(k) for k in custom.get("keywords", [])] + ["custom", "quick key", "atalho"],
                icon=str(custom.get("icon") or "system-run"),
                command=str(custom["command"]),
                shell=True,
            )
        )
    return actions


def notify_desktop(title: str, body: str) -> None:
    if shutil.which("notify-send"):
        try:
            subprocess.Popen(
                ["notify-send", "-a", "Cutefish Spotlight", title, body],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except Exception:
            pass


def execute_action(action: ActionItem) -> tuple[bool, str]:
    try:
        if action.shell and isinstance(action.command, str):
            subprocess.Popen(
                action.command,
                shell=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
        elif isinstance(action.command, list) and action.command:
            subprocess.Popen(
                action.command,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
        else:
            return False, "Comando vazio"
        notify_desktop("Spotlight — Concluído!", action.name)
        return True, "Concluído!"
    except Exception as exc:
        notify_desktop("Spotlight — Falhou!", f"{action.name}: {exc}")
        return False, f"Falhou: {exc}"
