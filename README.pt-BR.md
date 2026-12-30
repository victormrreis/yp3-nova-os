# YP3 NOVA OS — introdução em português

Queria navegar pela biblioteca de músicas de um tocador de MP3 com uma interface nova, aproveitando os drivers e o decodificador de áudio originais. No último teste físico, a tela **Músicas** apareceu. As teclas não deram resposta visível e, cerca de cinco segundos depois, o aparelho reiniciou sozinho.

> [!WARNING]
> **Pesquisa experimental de firmware. O desenvolvimento está em pausa.** Instalar uma imagem modificada pode inutilizar o aparelho. Ainda não há um método comprovado de recuperação se ele parar de ligar. Leia o [SECURITY.md](SECURITY.md) antes de qualquer intervenção. Os [testes no computador](#compilar-e-testar) dispensam o aparelho.

[Documentação em inglês](README.md) · [Estado atual](#estado-atual) · [Histórico dos testes](#histórico-resumido) · [Como participar](#como-participar)

## O que é

O NOVA é uma interface experimental feita com [LVGL](https://lvgl.io) para rodar dentro do firmware original de um tocador com chip **Smartlink SL6801**. A proposta é aproveitar o sistema de arquivos, o banco de músicas, o áudio e o Bluetooth do próprio aparelho. O nome “OS” ficou desde o início do projeto, que hoje se limita à interface e à integração com o firmware.

A unidade estudada usa processador ARMv7-M, memória flash SPI NOR de 2 MiB e tela SPI de 128 × 160 pixels. **Os endereços de memória documentados só valem para o firmware YP3 2.0.43.**

## Estado atual

- **No aparelho, com AG7 Hotfix**, a tela Músicas ficou parada no primeiro quadro. As listras pretas do teste anterior sumiram. Nenhuma tecla teve efeito visível antes do reinício. Ainda não se sabe o que o provocou.
- **No simulador para Windows**, a interface usa uma biblioteca fictícia. As [capturas de tela](README.md#screenshots) mostram o simulador. Não há fotos da interface no aparelho.
- **No código atual**, a versão AG7 Hotfix Final v2 pode ser reproduzida byte a byte. Ela nunca foi instalada no aparelho. Áudio, Bluetooth, favoritos e equalizador também aguardam testes físicos.

O [registro técnico](docs/CURRENT_STATUS.md) separa as versões, informa os valores de SHA-256 registrados e apresenta as hipóteses em aberto.

## Como funciona, em uma frase

Ao escolher **Gravador**, uma rotina de verificação confere a integridade do NOVA e, se tudo estiver certo, inicia uma segunda instância de LVGL que desenha pela rotina de LCD do aparelho. Se a verificação falhar, o fluxo volta ao Gravador original. Veja a [arquitetura](docs/architecture/ARCHITECTURE.md).

## Histórico resumido

| Versão | Resultado no aparelho |
|---|---|
| AG3 | Abriu o Gravador original. O desvio apontava para a página 10 em vez da 24. |
| AG4 | O Gravador original travou. O aparelho reiniciou depois de cerca de 10 segundos. |
| AG5 | Abriu o Gravador original. O desvio estava num diálogo de erro, fora do caminho normal. |
| AG6 | Nada abriu ao selecionar Gravador. |
| D1 | A tela ficou azul. Foi a primeira vez que o código do projeto desenhou diretamente no LCD. |
| D2 | A tela ficou vermelha. O temporizador deveria mudar a cor para verde. |
| AG7 | A interface apareceu com listras pretas. As teclas não responderam e o aparelho reiniciou. |
| AG7 Hotfix | A tela Músicas apareceu sem listras. As teclas não responderam e o aparelho reiniciou em cerca de 5 segundos. |
| AG7 Hotfix Final v2 | Versão gerada e **nunca testada no aparelho**. |

Registrei também as tentativas que falharam para que quem retomar o projeto possa partir do que já foi observado. Consulte o [histórico completo em inglês](docs/history/DEVELOPMENT_HISTORY.md) e os [relatórios originais](research/reports/), muitos em português, com os dados pessoais removidos.

## Compilar e testar

Os testes no computador usam dados fictícios. Para conferir os pré-requisitos, consulte o [guia de compilação](docs/getting-started/BUILDING.md).

```text
git clone --recurse-submodules https://github.com/victormrreis/yp3-nova-os.git
cd yp3-nova-os
python tests/run_host_tests.py          # testes no PC, com dados fictícios
python tools/host/build_firmware.py     # payload ARM (arm-none-eabi-gcc 14.2.Rel1)
```

Para gerar um pacote instalável, você precisa de uma cópia da memória flash do **seu próprio aparelho**. O repositório não distribui o firmware original.

## Riscos

- O aparelho pode travar, entrar em um ciclo de reinícios, corromper o firmware ou parar de ligar.
- Todas as versões que falharam no aparelho tinham passado nas verificações offline.
- Voltar à tela inicial depois de um reinício **não restaura o firmware original**. A imagem modificada permanece na memória flash.
- Faça backup do cartão e da memória flash antes de qualquer intervenção. Consulte as [limitações de recuperação](docs/recovery/RECOVERY.md).

## Como participar

O projeto aceita relatos de testes, traduções, melhorias na documentação, análises de firmware e correções em inglês ou português. Consulte o [guia de contribuição](CONTRIBUTING.md) e o [plano de desenvolvimento](ROADMAP.md). As revisões podem demorar durante a pausa.

## Licença

A [licença MIT](LICENSE) cobre o código. A documentação e as capturas de tela usam [CC BY 4.0](LICENSE-DOCS). Consulte os [avisos de terceiros](THIRD_PARTY_NOTICES.md) para os demais componentes.
