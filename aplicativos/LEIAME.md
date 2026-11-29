# aplicativos/ — o que aparece no menu

Instalado em `/usr/share/aplicativos/`. Cada programa da área de trabalho
se anuncia com um arquivo `.app` (como os `.desktop` do Linux):

```
nome=Terminal
comando=term
categoria=Sistema
icone=terminal.png
descricao=O shell numa janela
```

O `icone` é um PNG de 32 × 32 em `icones/` (os do NovaEra são desenhados
por `ferramentas/icones/gerar.py`). O menu do painel lê esta pasta quando
o servidor de janelas começa; para o seu programa aparecer, ponha um `.app`
aqui.
