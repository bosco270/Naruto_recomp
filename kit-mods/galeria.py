#!/usr/bin/env python3
"""Monta kit-mods/extraido/galeria.html com o retrato de cada código de personagem.

Uso: python kit-mods/galeria.py dump_iso\\SUA.iso
Abra o galeria.html no navegador e anote quem é cada código em docs/FORMATOS.md.
Tudo fica em kit-mods/extraido (fora do Git).
"""
import html, os, sys

here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, 'extraido')
sys.path.insert(0, here)
import ccs, cvm  # noqa: E402

if len(sys.argv) != 2:
    sys.exit(__doc__)
os.makedirs(os.path.join(out, 'retratos'), exist_ok=True)
cards = []
for name, off, size, data in cvm.scan(sys.argv[1]):
    if not (len(name) == 12 and name.startswith('3') and name.endswith('3pct.tmp')):
        continue
    code = name[1:4]
    for tid, w, h, psm, rgba in ccs.textures(data):
        if rgba:
            png = f'retratos/{code}_{tid}.png'
            ccs.png(os.path.join(out, png), w, h, rgba)
            cards.append((code, png))
cards.sort()
page = ['<!doctype html><meta charset="utf-8"><title>Códigos de personagem do UN5</title>',
        '<style>body{font:14px system-ui;background:#222;color:#eee;margin:24px}'
        '.g{display:grid;grid-template-columns:repeat(auto-fill,minmax(270px,1fr));gap:12px}'
        'figure{margin:0;background:#333;padding:8px;border-radius:8px}img{width:256px;image-rendering:pixelated;'
        'background:repeating-conic-gradient(#555 0 25%,#444 0 50%) 0 0/16px 16px}'
        'figcaption{font:600 16px monospace;margin-top:4px}</style>',
        f'<h1>{len(cards)} retratos</h1><p>Anote o personagem de cada código em docs/FORMATOS.md.</p><div class="g">']
page += [f'<figure><img src="{html.escape(p)}" alt="{c}"><figcaption>{c}</figcaption></figure>' for c, p in cards]
page.append('</div>')
open(os.path.join(out, 'galeria.html'), 'w', encoding='utf-8').write('\n'.join(page))
print(os.path.join(out, 'galeria.html'), len(cards), 'retratos')
