# Spotlight 3.3.0 — roteiro de comparação com macOS Tahoe 26

**Estado: paridade parcial.** Referência: Spotlight 181.4.6, macOS 26.
Alvo: CutefishOS, Wayland, Debian 13 amd64. Use arquivos e aplicativos equivalentes
nas duas máquinas. Registre escala, resolução e convenção de teclado (Command ou PC).

| Fluxo para reproduzir | Resultado esperado no Cutefish | Diferença conhecida |
|---|---|---|
| Abrir, mover o ponteiro, arrastar, fechar e reabrir | Pílula de 640 × 56; quatro botões se destacam dentro da largura. A posição é mantida na sessão. | Revelação só sobre a superfície Wayland. Sem persistência após reiniciar o residente. |
| Buscar e clicar numa categoria | Campo mantém o texto; resultados mudam; seleção inicial discreta. | Categorias locais fixas; o Mac também sugere fontes conforme a consulta. |
| `Ctrl+1`, setas, Enter | Grade de cinco colunas, abre o app indicado. | Sem seções inteligentes nem apps do iPhone. |
| `/PDF`, Enter, digitar parte do nome | Lista restrita aos PDFs do índice. | Subconjunto de palavras-chave; sem leitura do conteúdo dos PDFs. |
| Buscar um texto, selecionar com seta, Espaço, ↓, Esc | Prévia muda com a seleção; volta à lista sem abrir o arquivo. | Prévia interna de texto, imagens e metadados, sem plugins Quick Look. |
| `Ctrl+R` sobre arquivo; `Ctrl+C` sem seleção de texto | Abre a pasta; copia URI e caminho. | Não força o gerenciador a destacar o arquivo. |
| Reabrir e usar ↑ no campo vazio | Recupera consultas da sessão. | Histórico limitado à memória do residente. |
| Atribuir `em` à ação Enviar e-mail com `Ctrl+K`; buscar `em ana@example.org` | Coleta assunto e mensagem; prepara `mailto:`. | Depende do cliente padrão; sem envio automático, contatos ou sugestões de atalhos. |
| `Esc`, clique fora, repetir atalho durante várias buscas | Fecha e reabre sem reiniciar o processo. | Na convenção Command, o Meta lógico pode corresponder ao Alt físico. |

## Validação da versão 3.3.0

- Debian 13 amd64 em VM: 13 testes passaram, incluindo navegação entre grade e lista,
  consulta com espaços, seleção de categoria, prévia, retorno à busca, teclas rápidas,
  preparação de rascunho e indexação com inotify.
- Compositor Cutefish `--no-drm`: abertura repetida, arraste, Escape, clique fora,
  restauração de posição e Meta+Espaço (Alt físico na configuração da VM).
  O substituto de `xdg-open` recebeu `mailto:ana@example.org?subject=teste&body=oi`.
  O teste não enviou mensagem nem verificou a renderização pelo cliente de e-mail.
- Pacote: 21 arquivos conferidos, sem divergências de md5sums; REA
  `ev_eac0d0e110c2e514e0d8e052e44e7e5bf674fe01012f47a032644bafe2650e22`.

Quadros da interface nativa em modo headless, sobre fundo sólido para comparação.
O desfoque do compositor não aparece nesta montagem.

![Busca, tecla rápida, filtro e prévia](spotlight-3.3.0.png)

## Fontes e alcance

- [Guia de atalhos do macOS 26](https://support.apple.com/guide/mac-help/spotlight-keyboard-shortcuts-mh26783/26/mac/26),
  [filtros](https://support.apple.com/guide/mac-help/narrow-search-results-in-spotlight-mchl4d69efd3/26/mac/26)
  e [ações](https://support.apple.com/guide/mac-help/take-actions-and-shortcuts-in-spotlight-mchl4953dfeb/26/mac/26).
- Vídeos da Apple: [busca](https://www.apple.com/newsroom/videos/2025/autoplay/06/macos-tahoe-26-makes-the-mac-more-capable-productive-and-intelligent-than-ever/apple-wwdc25-macos-tahoe-26-spotlight-search/large_2x.mp4)
  e [e-mail](https://www.apple.com/newsroom/videos/2025/autoplay/06/macos-tahoe-26-makes-the-mac-more-capable-productive-and-intelligent-than-ever/apple-wwdc25-macos-tahoe-26-spotlight-actions-send-email/large_2x.mp4).
  No segundo, por volta de 1,5 s, a faixa de filtros fica acima dos resultados.
- Inventário REA `ev_9f1ecd239a1f14a41787a19ea675bef0d5ddb6a11633cc1d37a09ed0e2cbc1cd`.
  SHA-256 da fatia x86_64: `adc38a9af652fcc229a8ffe70babbc8cfeb2b95382e990bc8fb375cfad712d12`.
  Metadados Objective-C e desmontagem local: `goToTopLevelBrowsingFilterAt:`
  (0x1000a5180) encaminha o índice para 0x1000a5090; `quickLookPreviewItems:`
  (0x1000a74c0) salta para 0x1000a7aa0; `copy:` em 0x1000a7200.
  `standardWindowWidth` (0x1000933e0) delega ao `SpotlightUIShared`.
  Os endereços identificam funções, não comprovam tempos, dimensões ou atalhos.
- Sem captura de tela e Acessibilidade no Mac de referência, ainda não há medição
  sincronizada de quadros. A revisão visual em duas máquinas e a integração com
  clientes de e-mail reais permanecem pendentes.
