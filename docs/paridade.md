# Spotlight 3.4.0 — roteiro de comparação com macOS Tahoe 26

**Estado: paridade parcial.** Referência: Spotlight 181.4.6, macOS 26.
Alvo: CutefishOS, Wayland, Debian 13 amd64. Use arquivos e aplicativos equivalentes
nas duas máquinas. Registre escala, resolução e convenção de teclado (Command ou PC).

| Fluxo para reproduzir | Resultado esperado no Cutefish | Diferença conhecida |
|---|---|---|
| Abrir, mover o ponteiro, arrastar, fechar e reabrir | Pílula de 640 × 56; quatro botões se destacam dentro da largura. A posição é mantida na sessão. | Revelação só sobre a superfície Wayland. Sem persistência após reiniciar o residente. |
| Buscar e clicar numa categoria | Campo mantém o texto; filtros dependem dos resultados. | Só fontes locais; sem pesquisa interna de outros apps. |
| `Ctrl+1`, setas, Enter | Grade de cinco colunas com sugestões locais e seções por categoria. | Taxonomia XDG; sem apps do iPhone nem o modelo proprietário da Apple. |
| `/PDF`, Enter, digitar parte do nome | Lista restrita aos PDFs do índice. | Subconjunto de palavras-chave; sem leitura do conteúdo dos PDFs. |
| Buscar um texto, selecionar com seta, Espaço, ↓, Esc | Prévia muda com a seleção; volta à lista sem abrir o arquivo. | Prévia interna de texto, imagens e metadados, sem plugins Quick Look. |
| `Ctrl+R` sobre arquivo; `Ctrl+C` sem seleção de texto | Abre a pasta; copia URI e caminho. | Não força o gerenciador a destacar o arquivo. |
| Reabrir e usar ↑ no campo vazio | Recupera consultas da sessão. | Histórico limitado à memória do residente. |
| Atribuir `em` à ação Enviar e-mail com `Ctrl+K`; buscar `em ana@example.org` | Coleta assunto e mensagem; prepara `mailto:`. | Depende do cliente padrão; sem envio automático, contatos ou sugestões de atalhos. |
| `Esc`, clique fora, repetir atalho durante várias buscas | Fecha e reabre sem reiniciar o processo. | Na convenção Command, o Meta lógico pode corresponder ao Alt físico. |

## Por que o Spotlight.app da Apple não roda pelo Reef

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

## Movimento e classificação na versão 3.4.0

No vídeo de busca da Apple (1920 × 1080, 60 fps), a mudança para Aplicativos
ocorre em pares de quadros. Amostras de borda em x=743 e y=232, em pixels do vídeo:

| Quadro | 75 | 77 | 79 | 81 | 83 | 85 | 89 | 99 |
|---|---|---|---|---|---|---|---|---|
| Borda inferior aproximada | 200 | 340 | 474 | 695 | 849 | 927 | 959 | 951 |
| Borda direita do corpo aproximada | 1002 | 1100 | 1188 | 1297 | 1350 | 1370 | 1377 | 1373 |

As duas trajetórias normalizadas alimentam interpolação por tempo no toolkit.
A largura se acomoda antes da altura. O desfoque, o relevo da borda e a refração
continuam no compositor; o cliente sobrepõe uma camada translúcida com gradiente.
A captura oficial mostra a fusão ao entrar em Aplicativos, não estabelece a curva
exata de separação inicial. Os tempos são aproximações do vídeo, não constantes
extraídas da implementação privada.

A ordenação local combina uso, recência, período, compatibilidade MIME e escolhas
anteriores. O executável da Apple importa `PRSRankingItemRanker`,
`ResultPlatterBehavior.gridBrowse` e `shouldShowTopResultAboveFilterBar`;
isso não revela os pesos da classificação. No Cutefish, cálculo e conversão têm
prioridade acima dos filtros. Uma nova instalação ainda não tem sinais de uso.

## Validação da versão 3.4.0

Duas suítes em C++ passam no Debian 13 amd64: `test_spotlight` (89 verificações)
e `test_native` (127 verificações). O teste de quadros verifica que o painel
já se expande durante a fusão. Com três seções, as alturas observadas no toolkit
foram 56, 365, 534 e 530 px a 0, 100, 240 e 360 ms. A grade usa dados de teste
e ícones do Cutefish. O GIF inclui pausas para leitura nos estados estáveis.

![Transição da barra para a grade](../dist/spotlight-3.4.0-preview.gif)
![Filtros gerados a partir dos tipos encontrados](filtros-3.4.0.png)

No compositor `--no-drm`, a navegação com ponteiro abriu a grade em 640 × 530,
uma categoria em 640 × 302, voltou à grade e fechou. O rastreamento Wayland
registrou `set_glass_material`, `set_glass_tint`, `set_glass_rim`, `set_glass`,
`set_body_shape` e `set_shape`. O modo virtual não registra o serviço de captura;
as imagens acima são do toolkit sem composição. Ainda falta comparar o material
sobre o mesmo wallpaper e medir a latência em hardware real.

Pacote: 8 arquivos e 16 diretórios conferidos, sem divergências. REA
`ev_8fa080cb6394c7e3dab9a85fc7140636a82bde5b2b9cce54f1dfe6d6a672dc28`.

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
