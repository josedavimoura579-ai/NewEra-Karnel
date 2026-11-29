/*
 * usuario/bin/janelas.c - o servidor de janelas do NovaEra (só no modo
 * gráfico).
 *
 *   janelas                    abre e já começa: um terminal (term), o relogio e a calculadora
 *   janelas PROG...            abre e começa estes programas
 *   janelas -                  só o servidor (os programas vêm depois)
 *   janelas --sessao PROG...   a sessão de quem entrou pela tela de entrada
 *                              (login-grafico): Ctrl+Q sai da sessão
 *
 * Cada programa desenha a SUA janela numa memória compartilhada e conversa
 * com o servidor por um socket local (janela.h). O servidor só faz três
 * coisas:
 *   - COMPÕE a tela: o fundo e, por cima, cada janela, de trás para a
 *     frente, com a moldura (a barra de título, o X de fechar e a sombra);
 *   - leva o MOUSE: arrastar pela barra, trazer para a frente, fechar,
 *     mudar o tamanho pelo canto de baixo (se o programa deixar); os
 *     cliques dentro da janela vão para o programa dela;
 *   - leva o TECLADO para a janela da frente.
 * Se um programa morre, só a janela dele some. Ctrl+Q fecha tudo.
 *
 * Por dentro: uma thread para o mouse, uma para o teclado, uma para aceitar
 * conexões e uma para cada programa conectado. Todas mexem nas mesmas
 * janelas, então só uma de cada vez (o "mutex" g). Elas não desenham:
 * marcam o pedaço da tela que mudou e acordam a thread principal, a única
 * que compõe (o vídeo só aceita a tela de quem a abriu). Vários pedidos
 * seguidos (arrastar gera muitos) viram um desenho só.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <poll.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <dirent.h>
#include <time.h>
#include <grafico.h>
#include <janela.h>
#include "ulib.h"
#include "papel.h"

#define MAX_JANELAS  16
#define MAX_FILHOS   16
#define BARRA        28              /* a altura da barra de título */
#define SOMBRA       6
#define CTRL_Q       17
#define PAINEL       36              /* a altura do painel (embaixo) */
#define MAX_APPS     32

typedef struct {
    int   usada, id, fd;
    int   x, y;                      /* o canto da moldura na tela */
    int   l, a;                      /* o tamanho do conteúdo */
    gr_imagem_t conteudo;            /* os pontos que o programa desenha */
    char  titulo[48];
    int   redim;                     /* pode mudar de tamanho (JN_REDIMENSIONAVEL) */
    int   minimizada, maximizada;
    int   sx, sy, sl, sa;            /* o lugar e o tamanho de antes de maximizar */
} janela_t;

/* Os aplicativos do menu (os .app de /usr/share/aplicativos) */
typedef struct { char nome[40], comando[64], categoria[24]; gr_imagem_t *icone; } app_t;
static app_t apps[MAX_APPS];
static int n_apps;
static int menu_aberto, menu_sel = -1;
static void abrir_app(app_t *a);
static void sair(int codigo);

static pthread_mutex_t g = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  mudou = PTHREAD_COND_INITIALIZER;
#define MAX_SUJOS 8
typedef struct { int x, y, l, a; } ret_t;
static ret_t sujos[MAX_SUJOS];        /* os pedaços da tela para redesenhar */
static int n_sujos;
static gr_imagem_t *tela, *fundo;
static gr_fonte_t *negrito, *normal;
static janela_t janelas[MAX_JANELAS];
static janela_t *ordem[MAX_JANELAS];  /* ordem[0] é a de trás; ordem[n-1], a da frente */
static int n_janelas, proximo_id = 1, abertas_ate_agora;
static pid_t filhos[MAX_FILHOS];
static int n_filhos, sessao;

/* o mouse */
static janela_t *arrastando, *capturou;   /* a janela arrastada / que recebe o mouse até soltar */
static int arr_dx, arr_dy;
static janela_t *redimensionando;         /* a janela mudando de tamanho (pelo canto) */
static int red_x0, red_y0, red_l, red_a;  /* onde apertou; o tamanho novo */
static ret_t contorno;                    /* o contorno do tamanho novo (l = 0: nenhum) */
#define CANTO 14                          /* o canto de arrastar o tamanho */
#define MIN_L 120
#define MIN_A 60

static int L(janela_t *j) { return j->l + 2; }              /* a moldura inteira */
static int A(janela_t *j) { return j->a + BARRA + 1; }
/* A da frente: a de cima que não está minimizada */
static janela_t *frente(void)
{
    for (int i = n_janelas - 1; i >= 0; i--) if (!ordem[i]->minimizada) return ordem[i];
    return NULL;
}
static int area_a(void) { return tela->altura - PAINEL; }   /* a área das janelas (acima do painel) */

/* ------------------------------ Compor ---------------------------------- */

/* Copia uma imagem opaca (sem misturar: mais rápido), cortando nas bordas */
static void copiar_opaco(gr_imagem_t *d, int x, int y, const gr_imagem_t *o)
{
    int i0 = x < 0 ? -x : 0, j0 = y < 0 ? -y : 0;
    int i1 = o->largura, j1 = o->altura;
    if (x + i1 > d->largura) i1 = d->largura - x;
    if (y + j1 > d->altura) j1 = d->altura - y;
    if (i0 >= i1) return;
    for (int j = j0; j < j1; j++)
        memcpy(&d->pontos[(size_t)(y + j) * d->passo + x + i0], &o->pontos[(size_t)j * o->passo + i0],
               (size_t)(i1 - i0) * sizeof(gr_cor));
}

static void moldura(gr_imagem_t *v, janela_t *j, int x, int y)
{
    int ativa = j == frente();
    gr_preencher(v, x + SOMBRA, y + SOMBRA, L(j), A(j), GR_RGBA(0, 0, 0, 70));
    gr_degrade(v, x, y, L(j), BARRA, ativa ? GR_RGB(36, 87, 197) : GR_RGB(70, 84, 110),
               ativa ? GR_RGB(27, 58, 107) : GR_RGB(52, 62, 82), 1);
    gr_retangulo(v, x, y, L(j), A(j), ativa ? GR_CIANO : GR_RGB(90, 104, 130));
    gr_fonte_texto(v, negrito, x + 12, y + 6, j->titulo, 14, ativa ? GR_BRANCO : GR_RGB(190, 200, 215));
    int cx = x + L(j) - 16, cy = y + BARRA / 2;              /* o X de fechar */
    gr_disco(v, cx, cy, 8, ativa ? GR_RGB(220, 70, 60) : GR_RGB(110, 120, 140));
    gr_linha(v, cx - 3, cy - 3, cx + 3, cy + 3, GR_BRANCO);
    gr_linha(v, cx - 3, cy + 3, cx + 3, cy - 3, GR_BRANCO);
    cx -= 24;                                                /* minimizar: um traço */
    gr_disco(v, cx, cy, 8, GR_RGBA(255, 255, 255, ativa ? 50 : 30));
    gr_preencher(v, cx - 4, cy + 2, 9, 2, GR_BRANCO);
    if (j->redim) {                                          /* maximizar: um quadrado */
        cx -= 24;
        gr_disco(v, cx, cy, 8, GR_RGBA(255, 255, 255, ativa ? 50 : 30));
        gr_retangulo(v, cx - 4, cy - 4, 9, 9, GR_BRANCO);
        gr_preencher(v, cx - 4, cy - 4, 9, 2, GR_BRANCO);
    }
    copiar_opaco(v, x + 1, y + BARRA, &j->conteudo);
    if (j->redim) {                                          /* o canto: três risquinhos */
        int bx = x + L(j) - 2, by = y + A(j) - 2;
        for (int k = 4; k <= 12; k += 4) gr_linha(v, bx - k, by, bx, by - k, GR_RGBA(90, 104, 130, 200));
    }
}

/* ------------------------------ O painel -------------------------------- */

static int painel_y(void) { return tela->altura - PAINEL; }
#define MENU_BOTAO_L  112
#define RELOGIO_L     70
#define SAIR_L        34

/* Os botões das janelas: de MENU_BOTAO_L + 12 até antes do relógio */
static int botao_l(int n)
{
    int espaco = tela->largura - MENU_BOTAO_L - 12 - RELOGIO_L - SAIR_L - 12;
    int l = n ? espaco / n : 0;
    return l > 180 ? 180 : l;
}

static int n_usadas(void)
{
    int n = 0;
    for (int i = 0; i < MAX_JANELAS; i++) n += janelas[i].usada;
    return n;
}

/* Escreve cortado num retângulo (para títulos compridos) */
static void texto_em(gr_imagem_t *v, gr_fonte_t *f, int x, int y, int l, int a, const char *t, int tam, gr_cor c)
{
    if (x < 0 || y < 0 || l <= 0 || x + l > v->largura || y + a > v->altura) {   /* fora da vista: corta pelo gr_ */
        gr_fonte_texto(v, f, x, y + (a - gr_fonte_altura(f, tam)) / 2, t, tam, c);
        return;
    }
    gr_imagem_t r = { v->pontos + (size_t)y * v->passo + x, l, a, v->passo, 1 };
    gr_fonte_texto(&r, f, 0, (a - gr_fonte_altura(f, tam)) / 2, t, tam, c);
}

static void painel(gr_imagem_t *v, int ox, int oy)
{
    int W = tela->largura, y = painel_y() + oy;
    gr_degrade(v, ox, y, W, PAINEL, GR_RGB(14, 28, 56), GR_RGB(6, 13, 28), 1);
    gr_preencher(v, ox, y, W, 1, GR_RGBA(46, 196, 214, 160));
    /* o botão do menu: a logo e o nome */
    if (menu_aberto) gr_preencher(v, ox + 4, y + 4, MENU_BOTAO_L, PAINEL - 8, GR_RGBA(46, 196, 214, 70));
    static gr_imagem_t *logo;
    static int tentou;
    if (!tentou) { tentou = 1; logo = gr_carregar("/usr/share/nefs/exemplos/imagens/logo.png"); }
    if (logo) gr_escalar(v, ox + 10, y + 6, 24, 24, logo);
    gr_fonte_texto(v, negrito, ox + 40, y + 9, "Nova", 14, GR_BRANCO);
    gr_fonte_texto(v, negrito, ox + 40 + gr_fonte_largura(negrito, "Nova", 14), y + 9, "Era", 14, GR_LARANJA);
    /* as janelas abertas */
    int n = n_usadas(), bl = botao_l(n), bx = ox + MENU_BOTAO_L + 12;
    janela_t *f = frente();
    for (int i = 0; i < MAX_JANELAS; i++) {
        janela_t *j = &janelas[i];
        if (!j->usada) continue;
        gr_cor fundo_b = j == f ? GR_RGB(36, 87, 197) : j->minimizada ? GR_RGBA(255, 255, 255, 15) : GR_RGBA(255, 255, 255, 35);
        gr_preencher(v, bx + 2, y + 5, bl - 4, PAINEL - 10, fundo_b);
        if (j == f) gr_preencher(v, bx + 2, y + PAINEL - 7, bl - 4, 2, GR_CIANO);
        texto_em(v, normal, bx + 10, y + 5, bl - 18, PAINEL - 10, j->titulo, 13,
                 j->minimizada ? GR_RGB(150, 160, 180) : GR_BRANCO);
        bx += bl;
    }
    /* o relógio e o botão de sair */
    time_t agora = time(NULL);
    struct tm *t = localtime(&agora);
    char h[16], d[16];
    snprintf(h, sizeof h, "%02d:%02d", t->tm_hour, t->tm_min);
    snprintf(d, sizeof d, "%02d/%02d", t->tm_mday, t->tm_mon + 1);
    int rx = ox + W - SAIR_L - RELOGIO_L;
    gr_fonte_texto(v, negrito, rx + (RELOGIO_L - gr_fonte_largura(negrito, h, 14)) / 2, y + 3, h, 14, GR_BRANCO);
    gr_fonte_texto(v, normal, rx + (RELOGIO_L - gr_fonte_largura(normal, d, 11)) / 2, y + 20, d, 11, GR_RGB(159, 179, 207));
    int sx = ox + W - SAIR_L / 2 - 4, sy = y + PAINEL / 2;          /* sair: o símbolo de desligar */
    gr_circulo(v, sx, sy, 7, GR_RGB(255, 130, 110));
    gr_circulo(v, sx, sy, 6, GR_RGB(255, 130, 110));
    gr_preencher(v, sx - 3, sy - 10, 7, 8, GR_RGB(10, 20, 42));
    gr_preencher(v, sx - 1, sy - 10, 2, 9, GR_RGB(255, 130, 110));
}

/* ------------------------------ O menu ---------------------------------- */

#define MENU_L     270
#define CAT_A      24
#define ITEM_A     34

static int menu_altura(void)
{
    int a = 8, cats = 0;
    for (int i = 0; i < n_apps; i++) if (!i || strcmp(apps[i].categoria, apps[i - 1].categoria)) cats++;
    return a + cats * CAT_A + n_apps * ITEM_A + 6 + ITEM_A + 8;
}
static int menu_y(void) { return painel_y() - 4 - menu_altura(); }

/* O item (0..n_apps-1; n_apps = "Sair") na altura y, ou -1 */
static int menu_item(int x, int y)
{
    if (x < 6 || x >= 6 + MENU_L) return -1;
    int yy = menu_y() + 8;
    for (int i = 0; i < n_apps; i++) {
        if (!i || strcmp(apps[i].categoria, apps[i - 1].categoria)) yy += CAT_A;
        if (y >= yy && y < yy + ITEM_A) return i;
        yy += ITEM_A;
    }
    yy += 6;
    if (y >= yy && y < yy + ITEM_A) return n_apps;
    return -1;
}

static void menu(gr_imagem_t *v, int ox, int oy)
{
    int x = 6 + ox, y = menu_y() + oy, a = menu_altura();
    gr_preencher(v, x + 5, y + 6, MENU_L, a, GR_RGBA(0, 0, 0, 80));
    gr_preencher(v, x, y, MENU_L, a, GR_RGBA(10, 22, 46, 245));
    gr_retangulo(v, x, y, MENU_L, a, GR_RGBA(46, 196, 214, 170));
    int yy = y + 8;
    for (int i = 0; i < n_apps; i++) {
        if (!i || strcmp(apps[i].categoria, apps[i - 1].categoria)) {
            gr_fonte_texto(v, negrito, x + 14, yy + 6, apps[i].categoria, 12, GR_RGB(46, 196, 214));
            yy += CAT_A;
        }
        if (i == menu_sel) gr_preencher(v, x + 4, yy, MENU_L - 8, ITEM_A, GR_RGBA(36, 87, 197, 200));
        if (apps[i].icone) gr_escalar(v, x + 14, yy + 5, 24, 24, apps[i].icone);
        gr_fonte_texto(v, normal, x + 48, yy + 8, apps[i].nome, 14, GR_BRANCO);
        yy += ITEM_A;
    }
    gr_preencher(v, x + 10, yy + 2, MENU_L - 20, 1, GR_RGBA(255, 255, 255, 40));
    yy += 6;
    if (menu_sel == n_apps) gr_preencher(v, x + 4, yy, MENU_L - 8, ITEM_A, GR_RGBA(200, 60, 50, 200));
    gr_fonte_texto(v, normal, x + 48, yy + 8, sessao ? "Sair da sessão" : "Sair", 14, GR_RGB(255, 170, 160));
    gr_fonte_texto(v, normal, x + MENU_L - 92, yy + 10, "Alt+Tab, Ctrl+Q", 10, GR_RGB(120, 140, 170));
}

/* Lê os .app (nome=, comando=, categoria=, icone=) e ordena por categoria */
static void ler_apps(void)
{
    DIR *d = opendir("/usr/share/aplicativos");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && n_apps < MAX_APPS) {
        size_t k = strlen(e->d_name);
        if (k < 5 || strcmp(e->d_name + k - 4, ".app")) continue;
        char caminho[300], linha[160], icone[64] = "";
        snprintf(caminho, sizeof caminho, "/usr/share/aplicativos/%s", e->d_name);
        FILE *f = fopen(caminho, "r");
        if (!f) continue;
        app_t *a = &apps[n_apps];
        memset(a, 0, sizeof *a);
        strcpy(a->categoria, "Outros");
        while (fgets(linha, sizeof linha, f)) {
            linha[strcspn(linha, "\r\n")] = 0;
            char *v = strchr(linha, '=');
            if (!v || linha[0] == '#') continue;
            *v++ = 0;
            if (!strcmp(linha, "nome")) snprintf(a->nome, sizeof a->nome, "%s", v);
            else if (!strcmp(linha, "comando")) snprintf(a->comando, sizeof a->comando, "%s", v);
            else if (!strcmp(linha, "categoria")) snprintf(a->categoria, sizeof a->categoria, "%s", v);
            else if (!strcmp(linha, "icone")) snprintf(icone, sizeof icone, "%s", v);
        }
        fclose(f);
        if (!a->nome[0] || !a->comando[0]) continue;
        if (icone[0]) {
            snprintf(caminho, sizeof caminho, "/usr/share/aplicativos/icones/%s", icone);
            a->icone = gr_carregar(caminho);
        }
        n_apps++;
    }
    closedir(d);
    for (int i = 1; i < n_apps; i++)                         /* ordena: categoria, depois o nome */
        for (int j = i; j > 0; j--) {
            int c = strcmp(apps[j - 1].categoria, apps[j].categoria);
            if (c < 0 || (c == 0 && strcmp(apps[j - 1].nome, apps[j].nome) <= 0)) break;
            app_t t = apps[j]; apps[j] = apps[j - 1]; apps[j - 1] = t;
        }
}

/* Redesenha um retângulo da tela e manda o vídeo mostrar (só a thread principal) */
static void desenhar(int x, int y, int l, int a)
{
    if (x < 0) { l += x; x = 0; }
    if (y < 0) { a += y; y = 0; }
    if (x + l > tela->largura) l = tela->largura - x;
    if (y + a > tela->altura) a = tela->altura - y;
    if (l <= 0 || a <= 0) return;
    /* uma "janela" na imagem da tela: desenhar nela já corta no retângulo */
    gr_imagem_t v = { tela->pontos + (size_t)y * tela->passo + x, l, a, tela->passo, 1 };
    for (int j = 0; j < a; j++)
        memcpy(&v.pontos[(size_t)j * v.passo], &fundo->pontos[(size_t)(y + j) * fundo->passo + x],
               (size_t)l * sizeof(gr_cor));
    for (int i = 0; i < n_janelas; i++) {
        janela_t *j = ordem[i];
        if (j->minimizada) continue;
        if (j->x >= x + l || j->y >= y + a || j->x + L(j) + SOMBRA <= x || j->y + A(j) + SOMBRA <= y) continue;
        moldura(&v, j, j->x - x, j->y - y);
    }
    if (y + a > painel_y()) painel(&v, -x, -y);
    if (menu_aberto && x < 6 + MENU_L + 6 && y + a > menu_y()) menu(&v, -x, -y);
    if (contorno.l) {
        gr_retangulo(&v, contorno.x - x, contorno.y - y, contorno.l, contorno.a, GR_CIANO);
        gr_retangulo(&v, contorno.x - x + 1, contorno.y - y + 1, contorno.l - 2, contorno.a - 2, GR_CIANO);
    }
    gr_tela_mostrar(tela, x, y, l, a);
}

/* Marca um pedaço para redesenhar (juntando com um que já encosta nele) */
static void compor(int x, int y, int l, int a)
{
    if (l <= 0 || a <= 0) return;
    ret_t r = { x, y, l, a };
    for (int i = 0; i < n_sujos || n_sujos == MAX_SUJOS; i++) {
        if (i == n_sujos) i = 0;                          /* lotado: junta com o primeiro */
        ret_t *s = &sujos[i];
        int encosta = r.x <= s->x + s->l && s->x <= r.x + r.l && r.y <= s->y + s->a && s->y <= r.y + r.a;
        if (!encosta && n_sujos < MAX_SUJOS) continue;
        int x1 = s->x + s->l > r.x + r.l ? s->x + s->l : r.x + r.l;
        int y1 = s->y + s->a > r.y + r.a ? s->y + s->a : r.y + r.a;
        s->x = s->x < r.x ? s->x : r.x;
        s->y = s->y < r.y ? s->y : r.y;
        s->l = x1 - s->x;
        s->a = y1 - s->y;
        pthread_cond_signal(&mudou);
        return;
    }
    sujos[n_sujos++] = r;
    pthread_cond_signal(&mudou);
}

static void compor_janela(janela_t *j) { compor(j->x, j->y, L(j) + SOMBRA, A(j) + SOMBRA); }
static void compor_painel(void) { compor(0, painel_y(), tela->largura, PAINEL); }
static void compor_menu(void) { compor(0, menu_y(), 6 + MENU_L + 12, menu_altura() + 10); }

static void fazer_fundo(void)
{
    int l = tela->largura, a = tela->altura;
    fundo = gr_nova(l, a);
    papel_de_parede(fundo);
    gr_imagem_t *logo = gr_carregar("/usr/share/nefs/exemplos/imagens/logo.png");
    if (logo) { gr_escalar(fundo, l / 2 - 80, a / 2 - 130, 160, 160, logo); gr_liberar(logo); }
    int w = gr_fonte_largura(negrito, "NovaEra", 48);
    int x = (l - w) / 2;
    x += gr_fonte_texto(fundo, negrito, x, a / 2 + 40, "Nova", 48, GR_RGBA(255, 255, 255, 110));
    gr_fonte_texto(fundo, negrito, x, a / 2 + 40, "Era", 48, GR_RGBA(255, 106, 0, 130));
}

/* ------------------------------ Conversar ------------------------------- */

/* Manda um evento sem nunca travar o servidor: se o programa não está lendo
 * e o socket encheu, o evento se perde. */
static void enviar(janela_t *j, jn_msg_t *m)
{
    struct pollfd p = { j->fd, POLLOUT, 0 };
    if (poll(&p, 1, 0) <= 0 || !(p.revents & POLLOUT)) return;
    m->id = j->id;
    send(j->fd, m, sizeof *m, 0);
}

static void evento(janela_t *j, int tipo, int ev, int x, int y, int botoes, int tecla, int a)
{
    if (!j) return;
    jn_msg_t m;
    memset(&m, 0, sizeof m);
    m.tipo = tipo; m.evento = ev; m.x = x; m.y = y; m.botoes = botoes; m.tecla = tecla; m.a = a;
    enviar(j, &m);
}

/* Traz j para a frente (e avisa quem saiu e quem chegou) */
static void para_frente(janela_t *j)
{
    janela_t *antes = frente();
    if (antes == j) return;
    int k = 0;
    while (ordem[k] != j) k++;
    for (; k < n_janelas - 1; k++) ordem[k] = ordem[k + 1];
    ordem[n_janelas - 1] = j;
    if (antes) { evento(antes, JN_FOCO, 0, 0, 0, 0, 0, 0); compor_janela(antes); }
    evento(j, JN_FOCO, 0, 1, 0, 0, 0, 0);
    compor_janela(j);
    compor_painel();
}

static void minimizar(janela_t *j)
{
    if (j->minimizada) return;
    int era_frente = j == frente();
    j->minimizada = 1;
    if (arrastando == j) arrastando = NULL;
    if (capturou == j) capturou = NULL;
    compor_janela(j);
    if (era_frente) {
        evento(j, JN_FOCO, 0, 0, 0, 0, 0, 0);
        janela_t *f = frente();
        if (f) { evento(f, JN_FOCO, 0, 1, 0, 0, 0, 0); compor_janela(f); }
    }
    compor_painel();
}

static void restaurar(janela_t *j)
{
    if (j->minimizada) { j->minimizada = 0; compor_janela(j); }
    para_frente(j);
    compor_painel();
}

/* Maximizar (só quem muda de tamanho): ocupa a área toda; de novo, volta */
static void maximizar(janela_t *j)
{
    if (!j->redim) return;
    compor_janela(j);
    jn_msg_t m;
    memset(&m, 0, sizeof m);
    m.tipo = JN_REDIMENSIONAR;
    if (j->maximizada) {
        j->maximizada = 0;
        j->x = j->sx; j->y = j->sy;
        m.l = j->sl; m.a = j->sa;
    } else {
        j->maximizada = 1;
        m.l = tela->largura - 2;
        m.a = area_a() - BARRA - 1;
        j->sx = j->x; j->sy = j->y;
        /* (se a volta anterior se perdeu e ela ainda está do tamanho da tela, guarda o tamanho de antes) */
        if (!(j->sl && j->l == m.l && j->a == m.a)) { j->sl = j->l; j->sa = j->a; }
        j->x = 0; j->y = 0;
    }
    compor_janela(j);
    if (m.l != j->l || m.a != j->a) enviar(j, &m);
}

static void tirar(janela_t *j)
{
    int x = j->x, y = j->y, l = L(j) + SOMBRA, a = A(j) + SOMBRA, k = 0;
    int era_frente = j == frente();
    while (ordem[k] != j) k++;
    for (; k < n_janelas - 1; k++) ordem[k] = ordem[k + 1];
    n_janelas--;
    if (arrastando == j) arrastando = NULL;
    if (capturou == j) capturou = NULL;
    if (redimensionando == j) { redimensionando = NULL; compor(contorno.x, contorno.y, contorno.l, contorno.a); contorno.l = 0; }
    munmap(j->conteudo.pontos, (size_t)j->l * (size_t)j->a * 4);
    j->usada = 0;
    compor(x, y, l, a);
    compor_painel();
    if (era_frente && frente()) {
        evento(frente(), JN_FOCO, 0, 1, 0, 0, 0, 0);
        compor_janela(frente());
    }
}

static void criar(int fd, jn_msg_t *m)
{
    jn_msg_t r;
    memset(&r, 0, sizeof r);
    r.tipo = MSG_ERRO;
    janela_t *j = NULL;
    for (int i = 0; i < MAX_JANELAS && !j; i++) if (!janelas[i].usada) j = &janelas[i];
    int maxl = tela->largura - 2, maxa = tela->altura - BARRA - 1;
    if (!j || m->l <= 0 || m->a <= 0 || m->l > maxl || m->a > maxa) { send(fd, &r, sizeof r, 0); return; }
    m->shm[sizeof m->shm - 1] = 0;
    int shm = shm_open(m->shm, O_RDWR, 0);
    void *p = shm < 0 ? MAP_FAILED : mmap(NULL, (size_t)m->l * (size_t)m->a * 4, PROT_READ, MAP_SHARED, shm, 0);
    if (shm >= 0) close(shm);
    if (p == MAP_FAILED) { send(fd, &r, sizeof r, 0); return; }
    memset(j, 0, sizeof *j);
    j->usada = 1;
    j->id = proximo_id++;
    j->fd = fd;
    j->l = m->l;
    j->a = m->a;
    j->conteudo.pontos = p;
    j->conteudo.largura = m->l;
    j->conteudo.altura = m->a;
    j->conteudo.passo = m->l;
    j->conteudo._tela = 1;
    memcpy(j->titulo, m->titulo, sizeof j->titulo);
    j->titulo[sizeof j->titulo - 1] = 0;
    j->redim = (m->botoes & JN_REDIMENSIONAVEL) != 0;
    /* em cascata, sem sair da tela */
    int k = abertas_ate_agora++ % 8;
    j->x = 60 + 70 * k;
    j->y = 40 + 50 * k;
    if (j->x + L(j) > tela->largura) j->x = tela->largura - L(j);
    if (j->y + A(j) > area_a()) j->y = area_a() - A(j);
    if (j->x < 0) j->x = 0;
    if (j->y < 0) j->y = 0;
    janela_t *antes = frente();               /* (a da frente de verdade: não uma minimizada) */
    ordem[n_janelas++] = j;
    r.tipo = JN_CRIADA;
    r.id = j->id;
    r.x = j->x;
    r.y = j->y;
    send(fd, &r, sizeof r, 0);
    if (antes) { evento(antes, JN_FOCO, 0, 0, 0, 0, 0, 0); compor_janela(antes); }
    compor_janela(j);
    compor_painel();
}

/* O programa redesenhou numa memória nova, do tamanho novo */
static void trocar(janela_t *j, jn_msg_t *m)
{
    int maxl = tela->largura - 2, maxa = tela->altura - BARRA - 1;
    m->shm[sizeof m->shm - 1] = 0;
    if (m->l >= MIN_L && m->a >= MIN_A && m->l <= maxl && m->a <= maxa) {
        int shm = shm_open(m->shm, O_RDWR, 0);
        void *p = shm < 0 ? MAP_FAILED : mmap(NULL, (size_t)m->l * (size_t)m->a * 4, PROT_READ, MAP_SHARED, shm, 0);
        if (shm >= 0) close(shm);
        if (p != MAP_FAILED) {
            int x = j->x, y = j->y, l = L(j) + SOMBRA, a = A(j) + SOMBRA;
            munmap(j->conteudo.pontos, (size_t)j->l * (size_t)j->a * 4);
            j->l = m->l;
            j->a = m->a;
            j->conteudo.pontos = p;
            j->conteudo.largura = j->conteudo.passo = m->l;
            j->conteudo.altura = m->a;
            if (L(j) + SOMBRA > l) l = L(j) + SOMBRA;
            if (A(j) + SOMBRA > a) a = A(j) + SOMBRA;
            compor(x, y, l, a);
        }
    }
    evento(j, JN_TROCADA, 0, 0, 0, 0, 0, 0);      /* (a memória velha pode ir embora) */
}

static janela_t *da_conexao(int fd, int id)
{
    for (int i = 0; i < MAX_JANELAS; i++)
        if (janelas[i].usada && janelas[i].fd == fd && janelas[i].id == id) return &janelas[i];
    return NULL;
}

static int receber(int fd, jn_msg_t *m)
{
    char *p = (char *)m;
    size_t falta = sizeof *m;
    while (falta) {
        ssize_t n = recv(fd, p, falta, 0);
        if (n <= 0) return -1;
        p += n;
        falta -= (size_t)n;
    }
    return 0;
}

/* Uma thread por programa conectado */
static void *conexao(void *arg)
{
    int fd = (int)(long)arg;
    jn_msg_t m;
    while (receber(fd, &m) == 0) {
        pthread_mutex_lock(&g);
        janela_t *j = da_conexao(fd, m.id);
        if (m.tipo == JN_CRIAR) criar(fd, &m);
        else if (m.tipo == JN_MOSTRAR && j) {
            int x = m.x < 0 ? 0 : m.x, y = m.y < 0 ? 0 : m.y;
            int x1 = m.x + m.l > j->l ? j->l : m.x + m.l, y1 = m.y + m.a > j->a ? j->a : m.y + m.a;
            if (x1 > x && y1 > y) compor(j->x + 1 + x, j->y + BARRA + y, x1 - x, y1 - y);
        } else if (m.tipo == JN_TROCAR && j) {
            trocar(j, &m);
        } else if (m.tipo == JN_TITULO && j) {
            memcpy(j->titulo, m.titulo, sizeof j->titulo);
            j->titulo[sizeof j->titulo - 1] = 0;
            compor(j->x, j->y, L(j), BARRA);
            compor_painel();
        }
        pthread_mutex_unlock(&g);
    }
    /* o programa fechou (ou morreu): as janelas dele somem */
    pthread_mutex_lock(&g);
    for (int i = 0; i < MAX_JANELAS; i++) if (janelas[i].usada && janelas[i].fd == fd) tirar(&janelas[i]);
    pthread_mutex_unlock(&g);
    close(fd);
    return NULL;
}

/* ------------------------------ Mouse e teclado ------------------------- */

static janela_t *embaixo(int x, int y)
{
    for (int i = n_janelas - 1; i >= 0; i--) {
        janela_t *j = ordem[i];
        if (j->minimizada) continue;
        if (x >= j->x && x < j->x + L(j) && y >= j->y && y < j->y + A(j)) return j;
    }
    return NULL;
}

static void mover(janela_t *j, int x, int y)
{
    if (x < 40 - L(j)) x = 40 - L(j);                 /* um pedaço da barra fica sempre na tela */
    if (x > tela->largura - 40) x = tela->largura - 40;
    if (y < 0) y = 0;
    if (y > area_a() - BARRA) y = area_a() - BARRA;
    if (x == j->x && y == j->y) return;
    int x0 = j->x, y0 = j->y;
    j->x = x;
    j->y = y;
    int ex = x < x0 ? x : x0, ey = y < y0 ? y : y0;   /* o lugar velho e o novo juntos */
    int dx = x > x0 ? x - x0 : x0 - x, dy = y > y0 ? y - y0 : y0 - y;
    compor(ex, ey, L(j) + SOMBRA + dx, A(j) + SOMBRA + dy);
}

static void mouse(int x, int y, int b, int roda)
{
    static int antes;
    int apertou = b & ~antes, soltou = antes & ~b;
    antes = b;
    if (arrastando) {
        if (b & GR_ESQUERDO) mover(arrastando, x - arr_dx, y - arr_dy);
        else arrastando = NULL;
        return;
    }
    if (redimensionando) {
        janela_t *j = redimensionando;
        ret_t antes = contorno;
        red_l = j->l + x - red_x0;
        red_a = j->a + y - red_y0;
        if (red_l < MIN_L) red_l = MIN_L;
        if (red_a < MIN_A) red_a = MIN_A;
        if (red_l > tela->largura - 2 - j->x) red_l = tela->largura - 2 - j->x;
        if (red_a > area_a() - BARRA - 1 - j->y) red_a = area_a() - BARRA - 1 - j->y;
        ret_t novo = { j->x, j->y, red_l + 2, red_a + BARRA + 1 };
        if (!(b & GR_ESQUERDO)) {                       /* soltou: o programa redesenha no tamanho novo */
            redimensionando = NULL;
            contorno.l = 0;
            compor(antes.x, antes.y, antes.l, antes.a);
            if (red_l != j->l || red_a != j->a) {
                jn_msg_t m;
                memset(&m, 0, sizeof m);
                m.tipo = JN_REDIMENSIONAR;
                m.l = red_l;
                m.a = red_a;
                enviar(j, &m);
            }
            return;
        }
        contorno = novo;
        if (antes.l) compor(antes.x, antes.y, antes.l, antes.a);
        compor(novo.x, novo.y, novo.l, novo.a);
        return;
    }
    if (capturou) {                                     /* o botão foi apertado dentro dela */
        janela_t *j = capturou;
        evento(j, JN_MOUSE, soltou ? JN_SOLTOU : apertou ? JN_APERTOU : JN_MOVEU,
               x - j->x - 1, y - j->y - BARRA, b, 0, 0);
        if (!b) capturou = NULL;
        return;
    }
    if (menu_aberto) {                                  /* o menu aberto pega o mouse */
        int sel = menu_item(x, y);
        if (sel != menu_sel) { menu_sel = sel; compor_menu(); }
        if (!apertou) return;
        menu_aberto = 0;
        compor_menu();
        compor_painel();
        if (sel == n_apps) sair(0);
        else if (sel >= 0) abrir_app(&apps[sel]);
        else if (y >= painel_y() && x < MENU_BOTAO_L + 6) return;   /* (o próprio botão: só fecha) */
        if (sel >= 0 || y < painel_y()) return;
    }
    if (y >= painel_y()) {                              /* o painel */
        if (!(apertou & GR_ESQUERDO)) return;
        if (x < MENU_BOTAO_L + 6) { menu_aberto = 1; menu_sel = -1; compor_menu(); compor_painel(); return; }
        if (x >= tela->largura - SAIR_L - 4) { sair(0); return; }
        int bl = botao_l(n_usadas()), bx = MENU_BOTAO_L + 12;
        for (int i = 0; i < MAX_JANELAS; i++) {
            janela_t *w = &janelas[i];
            if (!w->usada) continue;
            if (x >= bx && x < bx + bl) {
                if (w == frente()) minimizar(w);    /* a da frente: minimiza; as outras: vêm para a frente */
                else restaurar(w);
                return;
            }
            bx += bl;
        }
        return;
    }
    janela_t *j = embaixo(x, y);
    if (roda && j && y >= j->y + BARRA)
        evento(j, JN_MOUSE, JN_RODA, x - j->x - 1, y - j->y - BARRA, b, 0, roda);
    if (!apertou || !j) return;
    para_frente(j);
    if (y < j->y + BARRA) {                             /* na barra de título */
        static janela_t *ultima;
        static u32 quando;
        int cx = j->x + L(j) - 16, cy = j->y + BARRA / 2;
        #define NO_BOTAO(bx) ((x - (bx)) * (x - (bx)) + (y - cy) * (y - cy) <= 81)
        if (NO_BOTAO(cx)) evento(j, JN_FECHAR, 0, 0, 0, 0, 0, 0);
        else if (NO_BOTAO(cx - 24)) minimizar(j);
        else if (j->redim && NO_BOTAO(cx - 48)) maximizar(j);
        else if (apertou & GR_ESQUERDO) {
            u32 agora = (u32)sys_tempo();
            if (ultima == j && agora - quando < 40) { maximizar(j); ultima = NULL; return; }   /* duplo clique */
            ultima = j;
            quando = agora;
            arrastando = j; arr_dx = x - j->x; arr_dy = y - j->y;
        }
        return;
    }
    if (j->redim && (apertou & GR_ESQUERDO) && x >= j->x + L(j) - CANTO && y >= j->y + A(j) - CANTO) {
        redimensionando = j;                            /* o canto de baixo: mudar o tamanho */
        red_x0 = x;
        red_y0 = y;
        return;
    }
    capturou = j;
    evento(j, JN_MOUSE, JN_APERTOU, x - j->x - 1, y - j->y - BARRA, b, 0, 0);
}

/* Abre um aplicativo do menu: o comando, separado nos espaços */
static void abrir_app(app_t *a)
{
    char cmd[64], *av[8];
    int n = 0;
    snprintf(cmd, sizeof cmd, "%s", a->comando);
    for (char *p = strtok(cmd, " "); p && n < 7; p = strtok(NULL, " ")) av[n++] = p;
    av[n] = NULL;
    pid_t pid;
    if (n && posix_spawnp(&pid, av[0], NULL, NULL, av, NULL) == 0 && n_filhos < MAX_FILHOS) filhos[n_filhos++] = pid;
}

/* Alt+Tab: a janela de trás vem para a frente (todas, uma de cada vez) */
static void alternar(void)
{
    if (n_janelas < 2 && !(n_janelas == 1 && ordem[0]->minimizada)) return;
    restaurar(ordem[0]);
}

static void *thread_mouse(void *x)
{
    (void)x;
    for (;;) {
        int mx, my, b;
        int roda = gr_mouse(&mx, &my, &b);
        pthread_mutex_lock(&g);
        mouse(mx, my, b, roda);
        pthread_mutex_unlock(&g);
    }
    return NULL;
}

static void terminal_cru(int ligar)
{
    msg_t m;
    msg_zera(&m);
    m.tipo = TERM_CRU;
    m.arg[0] = (u32)ligar;
    m.arg[1] = terminal_canal();
    sys_chamar(PID_TERMINAL, &m);
}

static void sair(int codigo)
{
    for (int i = 0; i < n_filhos; i++) kill(filhos[i], SIGTERM);
    terminal_cru(0);
    if (sessao) gr_tela_soltar(tela);       /* a tela de entrada volta já: sem piscar o console */
    else gr_tela_fechar(tela);
    exit(codigo);
}

static void *thread_teclado(void *x)
{
    (void)x;
    char b[32];
    long n;
    while ((n = read(0, b, sizeof b)) > 0) {   /* uma tecla (ou algumas) por leitura */
        int teclas[32], mods[32];
        int k = jn_teclas(b, (int)n, teclas, mods, 32);
        pthread_mutex_lock(&g);
        for (int i = 0; i < k; i++) {
            if (teclas[i] == CTRL_Q) sair(0);
            if (teclas[i] == '\t' && (mods[i] & JN_ALT)) { alternar(); continue; }
            if (menu_aberto && teclas[i] == 27) { menu_aberto = 0; compor_menu(); compor_painel(); continue; }
            evento(frente(), JN_TECLA, 0, 0, 0, mods[i], teclas[i], 0);
        }
        pthread_mutex_unlock(&g);
    }
    return NULL;
}

/* ------------------------------ Começo ---------------------------------- */

/* O relógio do painel: muda a cada minuto */
static void *thread_relogio(void *x)
{
    (void)x;
    int antes = -1;
    for (;;) {
        time_t agora = time(NULL);
        pthread_mutex_lock(&g);                    /* (o localtime devolve uma struct só, compartilhada) */
        int m = localtime(&agora)->tm_min;
        if (m != antes) {
            antes = m;
            compor(tela->largura - SAIR_L - RELOGIO_L, painel_y(), RELOGIO_L, PAINEL);
        }
        pthread_mutex_unlock(&g);
        sleep(1);
    }
    return NULL;
}

/* Os programas que o servidor começou e já terminaram: recolhe (senão viram "zumbis") */
static void *thread_filhos(void *x)
{
    (void)x;
    for (;;) {
        pid_t pid = wait(NULL);
        if (pid < 0) { sleep(1); continue; }
        pthread_mutex_lock(&g);                    /* tira da lista (senão ela enche e o sair erra o pid) */
        for (int i = 0; i < n_filhos; i++)
            if (filhos[i] == pid) { filhos[i] = filhos[--n_filhos]; break; }
        pthread_mutex_unlock(&g);
    }
    return NULL;
}

static void *thread_aceitar(void *arg)
{
    int ouvir = (int)(long)arg;
    for (;;) {
        int fd = accept(ouvir, NULL, NULL);
        if (fd < 0) continue;
        pthread_t t;
        pthread_create(&t, NULL, conexao, (void *)(long)fd);
        pthread_detach(t);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--sessao")) { sessao = 1; argv++; argc--; }
    negrito = gr_fonte_abrir(GR_FONTE_NEGRITO);
    normal = gr_fonte_abrir(GR_FONTE_NORMAL);
    if (!negrito || !normal) { fprintf(stderr, "janelas: não achei as fontes em /usr/share/fonts/dejavu\n"); return 1; }

    int ouvir = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un end;
    memset(&end, 0, sizeof end);
    end.sun_family = AF_UNIX;
    strcpy(end.sun_path, JN_SOCKET);
    if (ouvir < 0 || bind(ouvir, (struct sockaddr *)&end, sizeof end) < 0 || listen(ouvir, 8) < 0) {
        fprintf(stderr, "janelas: não consegui ouvir em %s (já tem um servidor de janelas?)\n", JN_SOCKET);
        return 1;
    }
    tela = gr_tela_abrir();
    if (!tela) { fprintf(stderr, "janelas: só no modo gráfico (bash run.sh grafico ou vnc)\n"); return 1; }
    fazer_fundo();
    ler_apps();
    desenhar(0, 0, tela->largura, tela->altura);
    terminal_cru(1);
    signal(SIGINT, sair);
    signal(SIGTERM, sair);

    pthread_t t;
    pthread_create(&t, NULL, thread_mouse, NULL);
    pthread_create(&t, NULL, thread_teclado, NULL);

    /* os programas para começar */
    static char *padrao[] = { "janelas", "term", "relogio", "calculadora", NULL };
    char **progs = argc > 1 ? argv : padrao;
    for (int i = 1; progs[i] && n_filhos < MAX_FILHOS; i++) {
        if (!strcmp(progs[i], "-")) continue;
        char *av[] = { progs[i], NULL };
        if (posix_spawnp(&filhos[n_filhos], progs[i], NULL, NULL, av, NULL) == 0) n_filhos++;
    }

    pthread_create(&t, NULL, thread_aceitar, (void *)(long)ouvir);
    pthread_create(&t, NULL, thread_filhos, NULL);
    pthread_create(&t, NULL, thread_relogio, NULL);

    /* a thread principal desenha o que as outras marcaram */
    pthread_mutex_lock(&g);
    for (;;) {
        while (!n_sujos) pthread_cond_wait(&mudou, &g);
        ret_t r = sujos[--n_sujos];
        desenhar(r.x, r.y, r.l, r.a);
    }
}
