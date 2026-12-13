#include "actions.h"

#include "config.h"
#include "json_util.h"
#include "platform.h"
#include "text.h"

#include <cmath>

namespace spotlight {
namespace {

std::string python_str(const Json& value)
{
    switch (value.type()) {
    case Json::Type::Null:
        return "None";
    case Json::Type::Bool:
        return value.toBool() ? "True" : "False";
    case Json::Type::Number: {
        const double number = value.toDouble();
        if (number == std::trunc(number) && std::abs(number) < 1e16)
            return std::to_string(static_cast<long long>(number));
        return format_fixed(number, 8);
    }
    case Json::Type::String:
        return value.toString();
    default:
        return json_dump_line(value);
    }
}

std::vector<std::string> first_available(const std::vector<std::pair<std::string, std::vector<std::string>>>& candidates)
{
    for (const auto& [binary, argv] : candidates) {
        if (which(binary))
            return argv;
    }
    return candidates.back().second;
}

} // namespace

Json ActionItem::to_json() const
{
    Json action = Json::object();
    action.insert("action_id", action_id);
    action.insert("name", name);
    action.insert("description", description);
    Json keyword_list = Json(Json::Array{});
    for (const auto& keyword : keywords)
        keyword_list.append(keyword);
    action.insert("keywords", keyword_list);
    action.insert("icon", icon);
    // Python's dataclass allows list[str] | str: the built-in actions carry a
    // list, while internal and custom actions carry a (possibly empty) string.
    if (command.empty()) {
        action.insert("command", command_text);
    } else {
        Json argv = Json(Json::Array{});
        for (const auto& argument : command)
            argv.append(argument);
        action.insert("command", argv);
    }
    action.insert("shell", shell);
    action.insert("internal", internal);
    return action;
}

ActionItem ActionItem::from_json(const Json& value)
{
    ActionItem action;
    action.action_id = json_string(value, "action_id");
    action.name = json_string(value, "name");
    action.description = json_string(value, "description");
    if (value.contains("keywords"))
        action.keywords = json_string_list(value["keywords"]);
    action.icon = json_string(value, "icon", "system-run");
    if (value.contains("command")) {
        const Json& command = value["command"];
        if (command.isString())
            action.command_text = command.toString();
        else if (command.isArray())
            action.command = json_string_list(command);
    }
    action.shell = value.contains("shell") && value["shell"].toBool();
    action.internal = json_string(value, "internal");
    return action;
}

std::vector<ActionItem> get_actions()
{
    std::vector<ActionItem> actions;

    auto add = [&](ActionItem action) { actions.push_back(std::move(action)); };

    add({"action:mail", "Enviar e-mail", "Preparar mensagem no aplicativo de e-mail",
         {"email", "mail", "mensagem", "enviar"}, "mail-message-new", {}, "", false, "compose_mail"});
    add({"action:reindex", "Reindexar Arquivos do Spotlight",
         "Atualiza imediatamente o índice SQLite FTS5 de arquivos e pastas",
         {"reindex", "index", "atualizar", "spotlight", "arquivos"}, "view-refresh", {}, "", false,
         "reindex"});
    add({"action:settings", "Preferências do Spotlight",
         "Configurar pastas indexadas, privacidade, tema e histórico de clipboard",
         {"settings", "preferencias", "config", "privacidade", "spotlight"}, "preferences-system", {}, "",
         false, "open_settings"});
    add({"action:clear_clipboard", "Limpar histórico antigo do Spotlight",
         "Apaga o banco local anterior à versão 3. O Cutefish gerencia o histórico atual.",
         {"clipboard", "limpar", "clear", "transferencia", "privacidade"}, "edit-clear", {}, "", false,
         "clear_clipboard"});
    add({"action:terminal", "Abrir Terminal", "Inicia o emulador de terminal do Cutefish / Debian",
         {"terminal", "shell", "console", "bash", "zsh", "cmd"}, "utilities-terminal",
         first_available({{"cutefish-terminal", {"cutefish-terminal"}},
                          {"x-terminal-emulator", {"x-terminal-emulator"}},
                          {"konsole", {"konsole"}},
                          {"gnome-terminal", {"gnome-terminal"}},
                          {"xterm", {"xterm"}}}),
         "", false, ""});
    add({"action:files", "Abrir Gerenciador de Arquivos (Home)",
         "Abre sua pasta pessoal no gerenciador de arquivos",
         {"finder", "files", "arquivos", "home", "pasta", "cutefish-filemanager"}, "system-file-manager",
         {"xdg-open", home_directory()}, "", false, ""});
    add({"action:system_settings", "Configurações do Sistema",
         "Abre o painel de configurações do CutefishOS / Debian",
         {"system settings", "ajustes", "configuracoes", "sistema", "preferencias"}, "preferences-system",
         first_available({{"cutefish-settings", {"cutefish-settings"}},
                          {"systemsettings", {"systemsettings"}},
                          {"gnome-control-center", {"gnome-control-center"}},
                          {"xdg-open", {"xdg-open", "settings://"}}}),
         "", false, ""});
    add({"action:screenshot", "Capturar Tela (Screenshot)",
         "Tira uma captura de tela usando a ferramenta do sistema",
         {"screenshot", "print", "captura", "tela", "grim", "spectacle"}, "applets-screenshooter",
         first_available({{"cutefish-screenshot", {"cutefish-screenshot"}},
                          {"spectacle", {"spectacle"}},
                          {"grim", {"sh", "-c", "grim \"$HOME/Pictures/screenshot-$(date +%Y%m%d-%H%M%S).png\""}},
                          {"gnome-screenshot", {"gnome-screenshot", "-i"}},
                          {"xfce4-screenshooter", {"xfce4-screenshooter"}}}),
         "", false, ""});
    add({"action:volume_mute", "Silenciar / Ativar Áudio",
         "Alterna o mudo da saída de áudio padrão (PipeWire / PulseAudio)",
         {"mute", "mudo", "audio", "som", "volume", "silenciar"}, "audio-volume-muted",
         first_available({{"wpctl", {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"}},
                          {"pactl", {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle"}},
                          {"amixer", {"amixer", "set", "Master", "toggle"}}}),
         "", false, ""});
    add({"action:empty_trash", "Esvaziar Lixeira",
         "Remove arquivos da lixeira do usuário (XDG Trash)",
         {"trash", "lixeira", "esvaziar", "empty", "apagar"}, "user-trash",
         first_available({{"gio", {"gio", "trash", "--empty"}},
                          {"rm", {"sh", "-c",
                                  "rm -rf \"$HOME/.local/share/Trash/files/\"* \"$HOME/.local/share/Trash/info/\"*"}}}),
         "", false, ""});
    add({"action:lock", "Bloquear Tela",
         "Bloqueia a sessão atual do usuário via logind / Cutefish",
         {"lock", "bloquear", "tela", "screen", "trancar"}, "system-lock-screen",
         first_available({{"cutefish-screenlocker", {"cutefish-screenlocker"}},
                          {"loginctl", {"loginctl", "lock-session"}}}),
         "", false, ""});
    add({"action:sleep", "Suspender Computador",
         "Coloca o sistema em modo de suspensão (systemctl suspend)",
         {"sleep", "suspender", "suspend", "dormir"}, "system-suspend", {"systemctl", "suspend"}, "",
         false, ""});
    add({"action:reboot", "Reiniciar Computador", "Reinicia o Debian 13 / CutefishOS com segurança",
         {"reboot", "restart", "reiniciar"}, "system-reboot", {"systemctl", "reboot"}, "", false, ""});
    add({"action:shutdown", "Desligar Computador",
         "Desliga o sistema com segurança (systemctl poweroff)",
         {"shutdown", "poweroff", "desligar"}, "system-shutdown", {"systemctl", "poweroff"}, "",
         false, ""});

    const std::vector<Json> custom_actions = load_custom_actions();
    for (size_t index = 0; index < custom_actions.size(); ++index) {
        const Json& custom = custom_actions[index];
        const std::string name = python_str(custom["name"]);
        ActionItem action;
        action.action_id = "custom:" + std::to_string(index) + ":" + name;
        action.name = name;
        const Json& description = custom["description"];
        const Json& command = custom["command"];
        action.description = json_truthy(description) ? python_str(description) : python_str(command);
        if (custom.contains("keywords")) {
            for (const Json& keyword : custom["keywords"].toArray())
                action.keywords.push_back(python_str(keyword));
        }
        action.keywords.insert(action.keywords.end(), {"custom", "quick key", "atalho"});
        const Json& icon = custom["icon"];
        action.icon = json_truthy(icon) ? python_str(icon) : "system-run";
        action.command_text = python_str(command);
        action.shell = true;
        actions.push_back(std::move(action));
    }
    return actions;
}

void notify_desktop(const std::string& title, const std::string& body)
{
    if (which("notify-send"))
        spawn_detached({"notify-send", "-a", "Cutefish Spotlight", title, body});
}

std::pair<bool, std::string> execute_action(const ActionItem& action)
{
    const bool has_shell = action.shell && !action.command_text.empty();
    if (!has_shell && action.command.empty())
        return {false, "Comando vazio"};

    const bool started = has_shell ? spawn_shell(action.command_text)
                                   : spawn_detached(action.command);
    if (!started) {
        const std::string detail = has_shell ? action.command_text : join(action.command, " ");
        notify_desktop("Spotlight — Falhou!", action.name + ": " + detail);
        return {false, "Falhou: " + detail};
    }
    notify_desktop("Spotlight — Concluído!", action.name);
    return {true, "Concluído!"};
}

} // namespace spotlight
