#!/usr/bin/env python3
"""ferramentas/icones/gerar.py - desenha os ícones dos aplicativos do NovaEra.

Ícones próprios, com as cores da logo (o azul da noite, o laranja do sol, o
ciano do horizonte). Cada um é desenhado 4x maior e diminuído (bordas
suaves). Gera aplicativos/icones/*.png (32 x 32).
    python3 ferramentas/icones/gerar.py
"""
import math, os
from PIL import Image, ImageDraw

N, E = 32, 4                       # o tamanho final e a escala de desenho
S = N * E
NOITE, AZUL, CIANO, LARANJA, AMARELO, BRANCO = (11, 30, 63), (36, 87, 197), (46, 196, 214), (255, 106, 0), (255, 201, 74), (245, 247, 250)
DESTINO = os.path.join(os.path.dirname(__file__), '..', '..', 'aplicativos', 'icones')

def base(cor_de, cor_ate):
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    grad = Image.new('RGBA', (S, S))
    gd = ImageDraw.Draw(grad)
    for y in range(S):
        t = y / (S - 1)
        gd.line([(0, y), (S, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(cor_de, cor_ate)) + (255,))
    mascara = Image.new('L', (S, S), 0)
    ImageDraw.Draw(mascara).rounded_rectangle([2 * E, 2 * E, S - 2 * E, S - 2 * E], radius=7 * E, fill=255)
    im.paste(grad, (0, 0), mascara)
    return im, ImageDraw.Draw(im)

def s(*v): return [x * E for x in v]

def terminal():
    im, d = base((30, 40, 60), NOITE)
    d.line(s(9, 12, 14, 16, 9, 20), fill=CIANO, width=3 * E // 1, joint='curve')
    d.line(s(16, 21, 23, 21), fill=BRANCO, width=2 * E)
    return im

def relogio():
    im, d = base(AZUL, NOITE)
    d.ellipse(s(7, 7, 25, 25), fill=BRANCO, outline=LARANJA, width=2 * E)
    d.line(s(16, 16, 16, 10), fill=NOITE, width=2 * E)
    d.line(s(16, 16, 20, 18), fill=NOITE, width=2 * E)
    d.ellipse(s(15, 15, 17, 17), fill=LARANJA)
    return im

def calculadora():
    im, d = base((70, 84, 110), (40, 50, 70))
    d.rounded_rectangle(s(8, 6, 24, 12), radius=E, fill=(200, 230, 215))
    for i in range(3):
        for j in range(3):
            cor = LARANJA if (i, j) == (2, 2) else BRANCO
            d.rounded_rectangle(s(8 + j * 6, 14 + i * 5, 12 + j * 6, 17 + i * 5), radius=E, fill=cor)
    return im

def bloco():
    im, d = base((255, 250, 235), (235, 228, 205))
    for k in range(4):
        d.line(s(8, 11 + k * 4, 24 - (k == 3) * 6, 11 + k * 4), fill=(110, 130, 170), width=E + E // 2)
    d.line(s(8, 7, 24, 7), fill=LARANJA, width=E * 2)
    return im

def rabisco():
    im, d = base(BRANCO, (220, 226, 236))
    pts = [(7 + i * 0.5, 20 + 6 * math.sin(i / 3.2)) for i in range(0, 37)]
    d.line([(x * E, y * E) for x, y in pts], fill=LARANJA, width=2 * E, joint='curve')
    d.line(s(9, 10, 22, 10), fill=AZUL, width=2 * E)
    d.ellipse(s(19, 12, 25, 18), fill=CIANO)
    return im

def bolas():
    im, d = base((16, 34, 70), (8, 18, 38))
    for cx, cy, r, cor in ((11, 20, 5, LARANJA), (21, 12, 4, CIANO), (21, 22, 3, AMARELO)):
        d.ellipse(s(cx - r, cy - r, cx + r, cy + r), fill=cor)
        d.ellipse(s(cx - r // 2 - 1, cy - r // 2 - 1, cx - r // 2 + 1, cy - r // 2 + 1), fill=(255, 255, 255, 170))
    return im

if __name__ == '__main__':
    os.makedirs(DESTINO, exist_ok=True)
    for f in (terminal, relogio, calculadora, bloco, rabisco, bolas):
        f().resize((N, N), Image.LANCZOS).save(os.path.join(DESTINO, f.__name__ + '.png'))
        print(f.__name__ + '.png')
