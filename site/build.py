#!/usr/bin/env python3
"""Builds the static site into ../docs (GitHub Pages).  python3 site/build.py
The newest cardputer/release/nxcockpit-cardputer-adv-X.Y.Z.bin is published with a web installer.
After the firmware has passed tests on real devices, set FW_TESTED to its version."""
import json, html, re, shutil, zipfile
from pathlib import Path
from i18n import LANGS

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "docs"
BASE = "https://chemobook.github.io/NXCockpit/"
GH = "https://github.com/chemobook/NXCockpit"
BIN = "nxcockpit-cardputer.bin"
CID = "atmosphere/contents/0100000000005357/"
FW_TESTED = ""  # version confirmed on a real Cardputer and Switch
_rel = sorted((ROOT / "cardputer/release").glob("nxcockpit-cardputer-adv-*.bin"),
              key=lambda p: [int(x) for x in p.stem.split("-")[-1].split(".")])
FW = _rel[-1] if _rel else None
HAS_FW = FW is not None
VER = FW.stem.split("-")[-1] if HAS_FW else ""

def path(l): return "" if l == "en" else l + "/"
def strip(s): return html.unescape(re.sub(r"<[^>]+>", "", s))
def items(a): return "".join(f"<li>{x}</li>" for x in a)

def page(l, t):
    up = "" if l == "en" else "../"
    url = BASE + path(l)
    e = html.escape
    alts = "".join(f'<link rel="alternate" hreflang="{c}" href="{BASE}{path(c)}">\n' for c in LANGS)
    alts += f'<link rel="alternate" hreflang="x-default" href="{BASE}">'
    faq = [(q, a.format(gh=GH)) for q, a in t["faq"]]
    ld = [
        {"@context": "https://schema.org", "@type": "SoftwareApplication", "name": "NXCockpit",
         "description": t["desc"], "url": url, "inLanguage": l, "applicationCategory": "UtilitiesApplication",
         "operatingSystem": "M5Stack Cardputer ADV, Nintendo Switch (Atmosphère)",
         "offers": {"@type": "Offer", "price": "0", "priceCurrency": "USD"}, "sameAs": GH},
        {"@context": "https://schema.org", "@type": "FAQPage", "mainEntity": [
            {"@type": "Question", "name": q, "acceptedAnswer": {"@type": "Answer", "text": strip(a)}} for q, a in faq]},
    ]
    opts = "".join(f'<option value="{c}"{" selected" if c == l else ""}>{d["name"]}</option>' for c, d in LANGS.items())
    # Only the English root redirects by browser language; a manual choice wins.
    redirect = ""
    if l == "en":
        redirect = ("<script>(function(){try{var s=" + json.dumps([c for c in LANGS]) +
            ";var c=localStorage.getItem('lang');if(!c){var n=navigator.languages||[navigator.language];"
            "for(var i=0;i<n.length&&!c;i++){var p=(n[i]||'').slice(0,2).toLowerCase();"
            "if(s.indexOf(p)>=0)c=p;else if(p==='uk'||p==='be'||p==='kk')c='ru'}}"
            "if(c&&c!=='en'&&s.indexOf(c)>=0)location.replace(c+'/'+location.hash)}catch(e){}})()</script>")
    if HAS_FW:
        fw = (f'<div class="btns"><esp-web-install-button manifest="{up}firmware/manifest.json">'
              f'<button class="btn" slot="activate">{t["b_install"]}</button>'
              f'<span slot="unsupported" class="note warn">{t["nosupport"]}</span>'
              f'<span slot="not-allowed" class="note warn">{t["nosupport"]}</span></esp-web-install-button>'
              f'<a class="btn alt" href="{up}firmware/{BIN}" download>{t["b_bin"]} · v{e(VER)}</a></div>'
              f'<p class="mut">{t["manual"].format(bin=BIN)}</p>')
        if VER != FW_TESTED:
            fw = f'<p class="note warn">{t["fw_status"].format(v=VER)}</p>' + fw
        script = f'<script type="module" src="{up}vendor/esp-web-tools/install-button.js"></script>'
    else:
        fw = f'<p class="note">{t["fw_wait"]}</p>'
        script = ""
    return f"""<!doctype html>
<html lang="{l}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{e(t["title"])}</title>
<meta name="description" content="{e(t["desc"])}">
<meta name="keywords" content="{e(t["keys"])}">
<link rel="canonical" href="{url}">
{alts}
<meta property="og:type" content="website">
<meta property="og:site_name" content="NXCockpit">
<meta property="og:title" content="{e(t["title"])}">
<meta property="og:description" content="{e(t["desc"])}">
<meta property="og:url" content="{url}">
<meta property="og:image" content="{BASE}og.png">
<meta name="twitter:card" content="summary_large_image">
<meta name="theme-color" media="(prefers-color-scheme: light)" content="#ffffff">
<meta name="theme-color" media="(prefers-color-scheme: dark)" content="#0f1216">
<link rel="icon" href="{up}favicon.svg" type="image/svg+xml">
<link rel="stylesheet" href="{up}style.css">
<script type="application/ld+json">{json.dumps(ld, ensure_ascii=False).replace("<", "\\u003c")}</script>
{redirect}
</head>
<body>
<header><div class="w"><a class="logo" href="./">NXCockpit</a>
<nav><a href="{GH}">GitHub</a>
<select id="lang" aria-label="{e(t["lang"])}">{opts}</select></nav></div></header>
<main class="w">
<h1>{t["h1"]}</h1>
<p class="lead">{t["lead"]}</p>
<div class="btns"><a class="btn" href="#cardputer">{t["b_fw"]}</a><a class="btn alt" href="#switch">{t["b_sw"]}</a></div>
<figure class="shots">{"".join(f'<img src="{up}shots/{"ru" if l == "ru" else "en"}-{n}.png" width="480" height="270" alt="NXCockpit Cardputer: {n}">' for n in ("overview", "cpu", "cheats"))}<figcaption class="mut">{t["shots"]}</figcaption></figure>
<section><h2>{t["h_what"]}</h2><div class="grid">{"".join(f'<div class="card"><h3>{a}</h3><p>{b}</p></div>' for a, b in t["what"])}</div></section>
<section><h2>{t["h_need"]}</h2><ul>{items(t["need"])}</ul><p class="mut">{t["tested"]}</p></section>
<section id="switch"><h2>{t["h_s1"]}</h2><ol>{items(t["s1"])}</ol>
<div class="btns"><a class="btn" href="{up}download/nxcockpit-switch.zip" download>{t["b_zip"]}</a></div>
<p>{t["tree_note"]}</p>
<pre><code>SD:/
└─ atmosphere/
   └─ contents/
      └─ 0100000000005357/
         ├─ exefs.nsp
         └─ toolbox.json</code></pre>
<p class="mut">{t["s1_auto"]}</p></section>
<section id="cardputer"><h2>{t["h_s2"]}</h2><ol>{items(t["s2"])}</ol>{fw}</section>
<section><h2>{t["h_s3"]}</h2><ol>{items(t["s3"])}</ol><p class="mut"><a href="{GH}/tree/main/cardputer#keys">{t["keys_link"]}</a></p></section>
<section><h2>{t["h_safe"]}</h2><p class="note warn">{t["safe"]}</p></section>
<section><h2>{t["h_faq"]}</h2>{"".join(f"<details><summary>{q}</summary><p>{a}</p></details>" for q, a in faq)}</section>
<section><h2>{t["thanks"][0]}</h2><p>{t["thanks"][1]}</p><p><a href="https://phonemaster.ge/" rel="noopener">{t["thanks"][2]} →</a></p></section>
</main>
<footer><div class="w"><p><a href="{GH}">{t["src"]}</a> · GPL-2.0</p><p>{t["foot"]}</p></div></footer>
<script>document.getElementById('lang').onchange=function(){{var c=this.value;try{{localStorage.setItem('lang',c)}}catch(e){{}}location.href='{up}'+(c==='en'?'':c+'/')||'./'}}</script>
{script}
</body>
</html>
"""

def main():
    keys = set(LANGS["en"])
    for c, t in LANGS.items():
        assert set(t) == keys, (c, set(t) ^ keys)
    OUT.mkdir(exist_ok=True)
    for c, t in LANGS.items():
        d = OUT / path(c); d.mkdir(exist_ok=True)
        (d / "index.html").write_text(page(c, t), encoding="utf-8")
    shutil.copy(ROOT / "site/style.css", OUT / "style.css")
    (OUT / "download").mkdir(exist_ok=True)
    with zipfile.ZipFile(OUT / "download/nxcockpit-switch.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for src, name in ((ROOT / "switch/release/exefs.nsp", "exefs.nsp"), (ROOT / "switch/toolbox.json", "toolbox.json")):
            i = zipfile.ZipInfo(CID + name, (2026, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; i.external_attr = 0o644 << 16
            z.writestr(i, src.read_bytes())
    shutil.copytree(ROOT / "site/shots", OUT / "shots", dirs_exist_ok=True)
    if HAS_FW:
        (OUT / "firmware").mkdir(exist_ok=True)
        shutil.copy(FW, OUT / "firmware" / BIN)
        (OUT / "firmware/manifest.json").write_text(json.dumps({"name": "NXCockpit", "version": VER, "new_install_prompt_erase": True,
            "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": BIN, "offset": 0}]}]}, indent=1) + "\n")
    urls = "".join(f"<url><loc>{BASE}{path(c)}</loc>" + "".join(
        f'<xhtml:link rel="alternate" hreflang="{a}" href="{BASE}{path(a)}"/>' for a in LANGS) + "</url>\n" for c in LANGS)
    (OUT / "sitemap.xml").write_text('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:xhtml="http://www.w3.org/1999/xhtml">\n' + urls + "</urlset>\n")
    (OUT / "robots.txt").write_text(f"User-agent: *\nAllow: /\nSitemap: {BASE}sitemap.xml\n")
    (OUT / ".nojekyll").write_text("")
    (OUT / "favicon.svg").write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32"><rect width="32" height="32" rx="7" fill="#0b62d6"/><path d="M7 21a9 9 0 0 1 18 0" fill="none" stroke="#fff" stroke-width="3" stroke-linecap="round"/><path d="M16 21l5-6" stroke="#fff" stroke-width="3" stroke-linecap="round"/></svg>\n')
    (OUT / "404.html").write_text(f'<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta name="robots" content="noindex"><title>404 · NXCockpit</title><link rel="stylesheet" href="/NXCockpit/style.css"><main class="w"><h1>404</h1><p><a href="/NXCockpit/">NXCockpit</a></p></main>\n')
    print("built", len(LANGS), "languages; firmware:", VER if HAS_FW else "not yet")

if __name__ == "__main__":
    main()
