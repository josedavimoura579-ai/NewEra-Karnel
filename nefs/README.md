# NEFS — NovaEra From Scratch

**O NEFS é uma ISO para você criar o seu próprio sistema operacional sobre
o microkernel NovaEra.** Você liga a ISO numa máquina virtual, ela abre um
terminal com o compilador e as ferramentas prontas, e o comando `nefs`
te leva do zero até a ISO do *seu* sistema.

O NEFS **não faz parte do microkernel**: o NovaEra continua puro na raiz
deste repositório. O NEFS é a oficina, separada, que usa o NovaEra como
modelo.

```
┌─────────────────── ISO do NEFS (a oficina) ───────────────────┐
│  Linux mínimo + BusyBox + cproc + QBE + nefs + QEMU + GRUB    │
│                                                               │
│     nefs novo meu-so  ──►  meu-so/  ──►  meu-so.iso           │
│                            (o SEU sistema, com o NovaEra)     │
└───────────────────────────────────────────────────────────────┘
```

## O compilador: cproc + QBE

```
arquivo .c → nefs-cpp → cproc → QBE → nefs-as → nefs-ld → programa do NovaEra
```

- **[cproc](https://sr.ht/~mcf/cproc/)** entende C11 e gera o código
  intermediário do QBE.
- **[QBE](https://c9x.me/compile/)** transforma esse código em assembly
  x86_64. São cerca de 10 mil linhas de C: dá para ler inteiro.
- **nefs-cpp** (pasta `ferramentas/`) é o pré-processador: `#include`,
  `#define`, `#if`... O cproc chama ele antes de compilar.
- **nefs-as**, **nefs-ld** e **nefs-ar** (pasta `ferramentas/`) montam,
  ligam e juntam bibliotecas. São do NEFS, pequenos e legíveis, e rodam
  também dentro do NovaEra. O `nefs-as` gera os mesmos bytes que o GNU as,
  e isso é testado.

Versões testadas juntas: **QBE 1.3** e **cproc** no commit `d1c53dd`
(fixados nas receitas de `portes/`). O cproc e o QBE rodam também dentro
do NovaEra: lá, `cproc -o ola ola.c` faz tudo, do C até o programa.

Para compilar com o cproc, o NovaEra respeita os limites dele:

- **sem assembly embutido** (`__asm__`): as instruções especiais ficam
  em `cpu.s`, `usuario/sys.s` e nos `crt0.s`;
- **sem `volatile`**: a memória de vídeo é acessada por
  `mem_escreve16()` e `mem_le16()`, também em assembly;
- **sem structs `packed`**: a TSS é um vetor de `u32`.

## O comando `nefs`

| Comando | O que faz |
|---|---|
| `nefs novo <pasta> [nome]` | cria um sistema novo a partir do NovaEra |
| `nefs comando <nome>` | cria um comando do shell em `usuario/bin/` (vai para o initrd) |
| `nefs programa <nome>` | cria um servidor que sobe no boot e o registra em `programas.lista` |
| `nefs compilar` | compila o sistema (cproc, ou clang fora da ISO) |
| `nefs rodar` | liga o sistema no QEMU (na ISO, a tela aparece no próprio terminal) |
| `nefs iso` | gera a ISO inicializável do sistema, com GRUB |
| `nefs info` | mostra nome, versão e programas do sistema |
| `nefs livro [n]` | lê o Livro do NEFS |
| `nefs ferramentas` | mostra o compilador e as ferramentas encontradas |

O `nefs` também funciona fora da ISO, em qualquer Linux ou no Termux:
sem o cproc instalado, ele usa o clang.

```sh
nefs/nefs novo meu-so "Sistema da Maria"
cd meu-so
../nefs/nefs compilar
../nefs/nefs rodar
```

## O Livro do NEFS

A pasta [`livro/`](livro/) tem o Livro 1, em português:

1. [O que é o NEFS](livro/01-o-que-e-o-nefs.md)
2. [Primeiros passos](livro/02-primeiros-passos.md)
3. [Como o NovaEra funciona](livro/03-como-o-novaera-funciona.md)
4. [O seu primeiro programa](livro/04-seu-primeiro-programa.md)
5. [A identidade do seu sistema](livro/05-a-identidade-do-seu-sistema.md)
6. [O NovaEra se compila sozinho](livro/06-o-novaera-se-compila.md)
7. [O disco e a ISO](livro/07-o-disco-e-a-iso.md)
8. [Sinais: o Ctrl+C e o `kill`](livro/08-sinais.md)
9. [Discos, partições e montagens](livro/09-discos-particoes-montagens.md)
10. [O ext2: o disco com dono e permissões](livro/10-o-ext2.md)
11. [Usuários, senhas e permissões](livro/11-usuarios-e-permissoes.md)
12. [Instalando o NovaEra no disco](livro/12-instalando-no-disco.md)
13. [Threads: um programa fazendo várias coisas ao mesmo tempo](livro/13-threads.md)
14. [Memória compartilhada: dois programas, a mesma memória](livro/14-memoria-compartilhada.md)
15. [Sockets: uma linha de conversa entre programas](livro/15-sockets.md)
16. [A tela gráfica](livro/16-a-tela-grafica.md)
17. [O mouse](livro/17-o-mouse.md)
18. [Desenhar](livro/18-desenhar.md)
19. [Letras bonitas](livro/19-letras-bonitas.md)
20. [O servidor de janelas](livro/20-o-servidor-de-janelas.md)
21. [A biblioteca das janelas](livro/21-a-biblioteca-das-janelas.md)
22. [O terminal gráfico](livro/22-o-terminal-grafico.md)
23. [O modo gráfico no boot](livro/23-o-modo-grafico-no-boot.md)
24. [O teclado brasileiro](livro/24-o-teclado.md)
25. [O painel e o menu](livro/25-o-painel-e-o-menu.md)

### Livro 2: o guia de instalação (`nefs guia`)

Instalar o NovaEra à mão, passo a passo, como no guia do Arch Linux:

1. [Antes de começar](guia/01-antes-de-comecar.md)
2. [Ligar pela ISO](guia/02-ligar-a-iso.md)
3. [Particionar o disco](guia/03-particionar.md)
4. [Formatar e montar](guia/04-formatar-e-montar.md)
5. [Instalar o sistema](guia/05-instalar-o-sistema.md)
6. [Configurar o sistema novo](guia/06-configurar.md)
7. [O carregador de boot](guia/07-carregador-de-boot.md)
8. [Reiniciar](guia/08-reiniciar.md)
9. [Depois da instalação](guia/09-depois-da-instalacao.md)

## Construindo a ISO do NEFS

Num Debian ou Ubuntu x86_64, com internet:

```sh
sudo bash nefs/iso/construir.sh
qemu-system-x86_64 -cdrom nefs/iso/nefs-0.1-x86_64.iso -m 1G
```

O script baixa e compila o QBE (de `c9x.me`) e o cproc (de `git.sr.ht`),
junta o kernel Linux do Ubuntu, o BusyBox, as ferramentas do NEFS, QEMU e GRUB,
e gera a ISO. Os fontes ficam guardados em `nefs/iso/fontes/`.

| Arquivo | O que é |
|---|---|
| `iso/construir.sh` | monta a ISO |
| `iso/raiz/init` | o primeiro programa que o Linux da ISO executa |
| `iso/raiz/etc/` | `inittab` (terminais na tela e na serial), `profile` e a mensagem de boas-vindas |

## Estado atual

- [x] Comando `nefs`: novo, programa, compilar, rodar, iso, info, livro
- [x] NovaEra configurável (`sistema.conf`, `programas.lista`) e sem `__asm__` no C
- [x] Livro 1 (7 capítulos)
- [x] ISO: boot, terminal, `nefs`, livro, QEMU dentro da ISO e geração de ISOs com GRUB, testados
- [x] **cproc + QBE dentro da ISO**: `nefs compilar` e `nefs iso`
      testados na própria ISO; o NovaEra compilado pelo cproc roda no QEMU
- [x] **Montador e ligador do NEFS** (`nefs-as`, `nefs-ld`, `nefs-ar`): o
      NovaEra não depende mais do NASM nem do binutils
- [x] **Autossuficiência**: dentro do NovaEra, `nefs compilar` recompila o
      sistema inteiro (núcleo, libc, programas, QBE e cproc)
- [x] Disco persistente (FAT32 em /disco) para guardar os projetos
- [x] **A ISO sem Linux** (o NovaEra puro, com o compilador, o `nefs`, o código
      e o livro; `nefs iso` gera ISOs lá dentro). Desde a 0.3 ela é o
      lançamento do **sistema NovaEra** (`ferramentas/novaera-iso.sh`, tags
      `novaera-v*`), separado do NEFS: o NEFS é só a oficina.
- [ ] Site do NEFS
- [ ] Livro 2: sistema de arquivos, memória compartilhada, drivers de disco

O roteiro completo, do terminal até a área de trabalho (modo manual estilo
Arch, modo pronto estilo Debian/Ubuntu e o XFCE4), está em
[`ROTEIRO.md`](ROTEIRO.md).
