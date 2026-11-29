# 25. O painel e o menu

A área de trabalho ganha o que todo sistema de janelas tem: um **painel**
embaixo e um **menu** dos programas. Agora dá para abrir programas sem
digitar nada, minimizar, maximizar e trocar de janela pelo teclado.

## Na prática

No modo gráfico, rode `janelas` (ou entre pela tela de entrada do sistema
instalado). Embaixo, o painel:

```
[ NovaEra ] [ Terminal 1 ] [ Calculadora ] [ Relógio ]          00:07  ⏻
```

- **O botão NovaEra** abre o menu, com os programas por categoria. Um
  clique abre o programa; Esc (ou um clique fora) fecha o menu.
- **Os botões das janelas:** um clique traz a janela para a frente; na
  janela que já está na frente, minimiza. As minimizadas aparecem apagadas.
- **O relógio** e o botão de **sair** (⏻), que encerra a sessão.

Na barra de título de cada janela há três botões: **maximizar** (o
quadrado, só nas que mudam de tamanho), **minimizar** (o traço) e
**fechar** (o X). O duplo clique na barra também maximiza (e, de novo,
volta ao tamanho de antes).

**Alt+Tab** traz para a frente a janela que está mais atrás, mesmo
minimizada. Apertando de novo, passa por todas.

## O menu lê uma pasta

O menu não tem a lista dos programas escrita no código. Ele lê a pasta
`/usr/share/aplicativos/`, onde cada programa tem um arquivo `.app`:

```
nome=Calculadora
comando=calculadora
categoria=Acessórios
icone=calculadora.png
descricao=Contas, com o mouse ou o teclado
```

Para o **seu** programa aparecer no menu, basta pôr um `.app` lá (e um
ícone de 32 × 32 em `icones/`). O Linux faz igual, com os arquivos
`.desktop` em `/usr/share/applications/`.

Os ícones do NovaEra são desenhados por um script
(`ferramentas/icones/gerar.py`), com as cores da logo: nada copiado de
outro sistema.

## Quem desenha o painel

O painel e o menu são desenhados pelo **próprio servidor de janelas**, não
por um programa separado. Ele já sabe tudo que o painel precisa (quais
janelas existem, qual está na frente, quais estão minimizadas) e já é o
único que desenha na tela. Um painel separado precisaria de mensagens
novas só para perguntar e mexer nas janelas dos outros programas. O GNOME
faz assim (o painel faz parte do "gnome-shell"); o XFCE faz do outro jeito
(o painel é um programa, o `xfce4-panel`).

## Minimizar e maximizar, por dentro

- **Minimizar** não fecha nada: a janela só deixa de ser desenhada e de
  receber cliques e teclas. O programa continua rodando (as bolas
  continuam quicando lá dentro).
- **Maximizar** guarda o lugar e o tamanho da janela, leva ela para o
  canto e pede ao programa o tamanho da área toda (acima do painel), com o
  mesmo `JN_REDIMENSIONAR` de puxar o canto (capítulo 21). Por isso só as
  janelas que mudam de tamanho podem maximizar.

## O relógio do painel

Uma thread do servidor confere a hora a cada segundo e, quando o minuto
muda, marca o pedacinho do relógio para redesenhar. Como sempre, quem
desenha de fato é a thread principal (capítulo 20).
