# Migração do Cutefish Spotlight de Python para C++20

Registro das decisões, do mapa de módulos e das provas de equivalência da
reescrita do pacote `cutefish_spotlight` (Python) para o núcleo C++ em
`src/spotlight/`. O guia seguido foi o playbook de modernização: preservar a
lógica, provar equivalência com execuções lado a lado, escrever os testes
primeiro e registrar cada decisão.

## Regras seguidas

1. **Lógica preservada.** Nomes de tabelas, SQL, esquemas, formato dos bancos
   SQLite, protocolo JSON do overlay, ordem dos resultados, pesos de
   classificação, mensagens e códigos de saída foram mantidos.
2. **Equivalência comprovada.** Cada módulo foi comparado com a implementação
   Python usando o mesmo estado de entrada (bancos, arquivos, configuração e
   ambiente XDG). As diferenças encontradas foram corrigidas ou registradas
   abaixo.
3. **Testes primeiro.** `tests/test_spotlight.cpp` e `tests/test_native.cpp`
   portam as asserções de `tests/test_spotlight.py` e `tests/test_native.py`
   antes da remoção do código antigo.
4. **Começar pequeno.** Funções puras (texto, SHA-256, MIME, INI, XML, plist)
   vieram antes dos módulos que dependem de processos, sockets e SQLite.

## Mapa de módulos

| Python | C++ | Observação |
|---|---|---|
| `config.py` | `config.h/.cpp` | XDG, configuração, exclusões, histórico e frecência |
| `calculator.py` | `calculator.h/.cpp` | parser recursivo do subconjunto aceito por `ast` |
| `apps.py` | `apps.h/.cpp` + `desktop.*` + `plist.*` | `.desktop`, Flatpak, Snap, Reef `.app` |
| `actions.py` | `actions.h/.cpp` | ações internas e Quick Keys |
| `clipboard_store.py` | `clipboard_store.h/.cpp` | histórico do compositor e SQLite |
| `dictionary.py` | `dictionary.h/.cpp` | `define`, URL direta, dicionário online via `curl` |
| `indexer.py` | `indexer.h/.cpp` | FTS5, `inotify`, plocate, recentes XDG |
| `engine.py` | `engine.h/.cpp` | pontuação, frecência, filtros e categorias |
| `ipc.py` | `ipc.h/.cpp` | JSON por linha em `AF_UNIX` |
| `shortcuts.py` | `shortcuts.h/.cpp` | `busctl` para `org.cutefish.Shortcuts1` |
| `controller.py` | `controller.h/.cpp` | processo residente, CLI e ponte com o overlay |
| `daemon.py` | `daemon.h/.cpp` | `cutefish-spotlightd` |
| `build_deb.py` | `tools/build_deb.cpp` | empacotador determinístico com liblzma |
| `text.py` (implícito) | `text.h/.cpp` | `lower`/`casefold`, fatiamento por code point, `round` |

Dependências novas: apenas `libsqlite3` (já exigida indiretamente pelo índice) e
`liblzma` no empacotador. JSON usa `cutefish::base::json::Value` do toolkit.
Não foram adicionados `libcurl`, `nlohmann`, `libarchive` ou `pugixml`; SHA-256,
MD5 do pacote, parser INI, XML/binário plist, tabela MIME e decodificação de URL
foram implementados no projeto.

## Compilar, testar e empacotar

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/build_deb            # grava dist/cutefish-spotlight_3.4.0_amd64.deb
```

O empacotador lê `build/overlay`, `build/cutefish-spotlight` e
`build/cutefish-spotlightd`, além de `packaging/usr`, `packaging/etc` e
`packaging/debian`, e valida que o overlay é ELF x86-64, como antes.

## Provas de equivalência

Comparações executadas no Debian 13 amd64, com a implementação Python ainda
presente, sobre o mesmo estado (árvore de arquivos, bancos copiados após
`wal_checkpoint(TRUNCATE)`, mesma configuração e mesmas variáveis XDG).

| Área | Casos | Resultado |
|---|---|---|
| Calculadora | 132 expressões | 0 diferenças |
| Conversões | 71 grandezas | 0 diferenças |
| Configuração | padrão, overrides, JSON inválido | bytes idênticos |
| Exclusões de caminho | 7 caminhos, 4 regras | idêntico |
| MIME | 3.210 extensões | 0 divergências |
| XML/plist | XML, binário e inválido | idêntico ao `plistlib` |
| `.desktop` | 11 arquivos | idêntico |
| `browse_sections` | 1 catálogo | idêntico |
| Dicionário | 29 consultas + 29 URLs | idêntico |
| Índice (rebuild) | 14 arquivos | linhas idênticas (hash, mtime, MIME, conteúdo) |
| Índice (busca) | 13 consultas + recentes 5/12/50 | idêntico |
| Índice incremental | alteração, inclusão, remoção, `upsert`, `remove` | idêntico |
| Limite de arquivos | `max_indexed_files=4` | idêntico |
| Motor | 58 consultas + filtros contextuais | idêntico |
| `fuzzy_score` | 36 pares | idêntico |
| `controller.row` | 128 combinações | idêntico |
| `controller.preview` | 16 tipos de arquivo | idêntico |
| `mail_uri` | 11 endereços | idêntico |
| Atalhos (`busctl`) | 16 cenários, incluindo conflito e falha | mesmas chamadas e respostas |
| URI `spotlight://` | 16 formatos | idêntico |
| IPC | ida e volta Python→C++ e C++→C++ | idêntico |
| Fluxo do overlay | 7 mensagens (`query`, `preview`, `activate`) | idêntico |
| Daemon | `ping`, `status`, `clear_clipboard`, comando inválido | idêntico |
| Pacote `.deb` | 21 membros comuns | conteúdo e permissões idênticos |

Testes C++ finais: `test_spotlight` com 89 verificações e `test_native` com 127
verificações, ambos sob `-Wall -Wextra -Wpedantic -Werror`. A suíte nativa abre o
overlay real em `--headless` e percorre quadros, teclado, filtros e seções.

As duas suítes também passam compiladas com AddressSanitizer e
UndefinedBehaviorSanitizer. `test_spotlight` passa com detecção de vazamentos
ligada; em `test_native` ela fica desligada para o processo filho do overlay,
porque o `libfontconfig` do toolkit aloca memória no encerramento.

## Decisões e desvios documentados

- **JSON no disco.** `json_dump_python` reproduz
  `json.dumps(..., indent=2, ensure_ascii=False)`, inclusive a quebra de linha
  final e `"excluded_paths": []`, mantendo `config.json` byte a byte.
- **JSON no socket.** O texto pode diferir em detalhes sem significado JSON:
  Python escreve `62.0` e o toolkit escreve `62`; `json.dumps` do IPC escapa
  não-ASCII, enquanto o C++ envia UTF-8 cru. O conteúdo decodificado é o mesmo;
  os comparadores usam igualdade de JSON e tolerância de `1e-6` para números.
- **Configuração com tipos errados.** `SpotlightConfig::load` valida o tipo de
  cada campo e ignora valores incompatíveis. O Python fazia `setattr` cego, o
  que contaminava o objeto e estourava mais tarde em usos como
  `window_width="wide"`. Só afeta arquivos editados à mão; configurações geradas
  pelo próprio aplicativo são idênticas.
- **`--bind`/`--unbind` sem DBus.** O Python deixava a exceção do `busctl`
  aparecer como traceback. O binário C++ imprime `Atalho: ...` em `stderr` e
  mantém o código de saída 1. A resposta de sucesso continua sendo o `dict`
  Python impresso (`{'result': 'success', 'keys': 'Super+Space'}`).
- **`--help`.** O texto é uma linha de uso equivalente, não a formatação do
  `argparse`; abreviações sem ambiguidade (`--backgrou`, `--stat`) continuam
  aceitas.
- **`UsageStateStore` e testes de horário.** `record_use` e
  `get_frecency_scores` aceitam um instante opcional no lugar do
  `unittest.mock.patch("time.localtime")`; a produção usa `time(nullptr)`.
- **`__int128`.** Os literais inteiros grandes usam `__extension__ typedef
  __int128`, escondendo a extensão do GCC do `-Wpedantic`.
- **Pacote.** `packaging/usr/bin/cutefish-spotlight` e
  `cutefish-spotlightd` deixaram de ser scripts Python; os binários compilados
  ocupam esses caminhos. `python3` saiu de `Depends` e entrou `libsqlite3-0`.
  O restante do leiaute, scripts `postinst`/`prerm`/`postrm`, unidades systemd,
  autostart, `.desktop` e ícone é o mesmo.

## Reversão

O histórico do git mantém a implementação Python, os testes `unittest` e
`build_deb.py`. Para voltar atrás, restaure esses arquivos e o
`packaging/usr/bin/*` anterior; os bancos SQLite e o protocolo do overlay não
mudaram, então o estado do usuário continua compatível.
