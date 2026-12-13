# Desempenho e tamanho

Números de referência medidos durante a migração de Python para C++20. Servem para comparar
as duas implementações, não como promessa de desempenho em qualquer máquina.

## Ambiente e método

- Debian 13 amd64, GCC 14, `-O3` na biblioteca C++.
- Python 3.13 com a implementação antiga; o mesmo SQLite nos dois casos.
- Índice com **2.100 entradas** (2.000 arquivos de texto e 100 pastas), 37 aplicativos.
- **1.000 consultas** mistas no motor e **1.000 buscas diretas** no índice.
- Melhor tempo de três execuções; cache do sistema operacional aquecido.
- As duas versões devolveram a mesma quantidade de resultados em todas as cargas, então o
  trabalho realizado foi equivalente.

## Tempo

| Carga | Python | C++ | Ganho | Por operação |
|---|---:|---:|---:|---:|
| Calculadora, 20 mil expressões | 0,308 s | 0,064 s | 4,8× | 15,4 µs → 3,2 µs |
| `fuzzy_score`, 100 mil pares | 0,084 s | 0,035 s | 2,4× | 0,84 µs → 0,35 µs |
| Busca no índice, 1.000 consultas | 2,855 s | 2,790 s | 1,02× | 2,85 ms → 2,79 ms |
| Rebuild, 2.100 entradas | 0,232 s | 0,168 s | 1,4× | 110 µs → 80 µs por entrada |
| Motor completo, 1.000 consultas | 4,027 s | 3,496 s | 1,2× | 4,03 ms → 3,50 ms |
| Startup da CLI (`--help`) | 193 ms | 3,5 ms | 55× | — |
| Inicialização fria do motor | 54,4 ms | 13,4 ms | 4,1× | — |

O startup em Python inclui interpretador, importação de `controller`, `subprocess`,
`urllib`, `sqlite3` e do pacote. O C++ já está em código de máquina e só carrega as
bibliotecas compartilhadas do toolkit e do SQLite.

## Memória

Pico de RSS do processo inteiro durante a carga, não de uma consulta isolada:

| Carga | Python | C++ | Redução |
|---|---:|---:|---:|
| Motor completo, 1.000 consultas | 101,4 MB | 11,7 MB | 8,7× |
| Calculadora, 20 mil expressões | 31,5 MB | 11,9 MB | 2,6× |
| Rebuild do índice | 32,0 MB | 11,9 MB | 2,7× |
| `fuzzy_score`, 100 mil pares | 46,7 MB | 14,9 MB | 3,1× |

O valor alto do motor em Python vem do lote de 1.000 consultas, com uma conexão SQLite por
consulta e muitos objetos temporários. O residente C++ mantém o consumo estável.

## Tamanho do pacote

| | Python (3.4.0 antigo) | C++ (3.4.0 novo) | Diferença |
|---|---:|---:|---:|
| `.deb` comprimido | 76.320 B (74,5 KiB) | 456.052 B (445,4 KiB) | 5,98× |
| Tamanho instalado | 243 KiB | 1.721 KiB | 7,08× |
| Código da aplicação | 118.959 B em 13 `.py` | 1.581.904 B em 2 ELF | — |
| Dependência de execução | `python3 (>= 3.11)` | `libsqlite3-0` | trocada |

O overlay é o mesmo código nos dois pacotes. O binário novo ficou ~50 KB maior apenas por
diferença de build (o antigo estava *stripped*), o que representa cerca de 10 KB no `.deb`.

O crescimento do pacote é o preço de trocar 119 KB de Python por dois binários compilados.
Em troca, não é preciso instalar nem iniciar o interpretador Python, o consumo de memória cai
e a inicialização fica cerca de 55× mais rápida.

## O que isso significa para o uso diário

- **Primeira abertura e login:** o ganho de startup é perceptível, principalmente no daemon e
  na inicialização automática da sessão.
- **Consultas no dia a dia:** como o processo é residente, cada busca já era rápida; a média de
  3,5 ms no C++ contra 4,0 ms no Python muda pouco a sensação de uso.
- **Índice e busca:** o gargalo é o SQLite/FTS5, que já é C nativo no Python. Reescrever a
  camada de cima não acelera o banco.
- **Máquinas modestas:** a queda de memória (8,7× no lote de consultas) e a ausência do
  interpretador ajudam mais do que os ganhos de CPU.

## Onde ainda dá para melhorar

Reaproveitar uma única conexão SQLite no processo residente, com statements preparados,
reduziria o custo por consulta. Isso não foi feito porque a implementação Python abria uma
conexão por busca e a prioridade da migração era preservar o comportamento. Também é possível
remover os símbolos dos binários no empacotamento, o que levaria o `.deb` para cerca de
417 KiB (427 kB).
