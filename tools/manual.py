#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The PDF manual: build/Conduit-manual.pdf (make manual).

  python3 tools/manual.py <the desktop build> <version> <out.pdf>

The words are docs/manual/manual.html and docs/manual/controls.txt. The rest comes from the app as it is in this
build: it plays four loops (tools/manual_loops.py), takes a picture of each screen, and lists its settings and MIDI
targets (--manual, src/selftest.c). It stops with an error when the manual and the app don't agree: a setting without
its words, words for a setting that has gone, a picture missing or never shown, or a button in the README's Controls
that the button chart hasn't got. Needs Chrome or Chromium ($CHROME), pdftotext (poppler), numpy and Pillow.
"""
import glob
import html
import os
import re
import shutil
import subprocess
import sys
import wave

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOC = os.path.join(ROOT, "docs/manual")
WORK = os.path.join(ROOT, "build/manual")


def die(msg):
    sys.exit("manual: " + msg)


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def run_app(app):
    """the app's tour: pictures (as JPEGs) and lists, in WORK"""
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK + "/recordings")
    subprocess.run([sys.executable, ROOT + "/tools/manual_loops.py", WORK], check=True)
    with wave.open(WORK + "/loop4.wav") as w:   # what the take in the picture records
        a = np.frombuffer(w.readframes(w.getnframes()), "<i2").astype("<f4") / 32768
    np.tile(a, 20).tofile(WORK + "/in.raw")
    env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILEIN="in.raw", SDL_DISKAUDIOFILE="out.raw",
               SDL_VIDEODRIVER="dummy", CONDUIT_WINDOWED="1", CONDUIT_REC_DIR="recordings", CONDUIT_CFG="conduit.cfg",
               CONDUIT_AUDIO_TXT="audio.txt")
    env.pop("CONDUIT_AUDIO_PATH", None)
    with open(WORK + "/app.log", "w") as log:
        rc = subprocess.run([os.path.abspath(app), "--manual", "."], cwd=WORK, env=env, stderr=log, timeout=180).returncode
    if rc:
        sys.stderr.write(read(WORK + "/app.log")[-3000:])
        die(f"the app's tour failed (status {rc})")
    for f in glob.glob(WORK + "/*.ppm"):
        Image.open(f).save(f[:-3] + "jpg", quality=90, subsampling=0)
        os.remove(f)


def load_words(path):
    words, page = {}, None
    for n, line in enumerate(read(path).splitlines(), 1):
        if line.startswith("## "):
            page = line[3:].strip()
        elif line.strip() and not line.startswith("#"):
            name, sep, text = line.partition(": ")
            if not sep or (page, name) in words:
                die(f"controls.txt line {n}: no 'Name: text', or the name twice")
            words[page, name] = text.strip()
    return words


class Manual:
    def __init__(self, version):
        self.errors, self.used, self.tables = [], set(), set()
        self.version = version
        self.rows = [r.split("\t") for r in read(WORK + "/controls.tsv").splitlines()]
        self.words = load_words(DOC + "/controls.txt")
        have = {(r[0], r[4]) for r in self.rows}
        for page, name in sorted(have - self.words.keys()):
            self.errors.append(f"{page} has a setting '{name}' that docs/manual/controls.txt doesn't explain")
        for page, name in sorted(self.words.keys() - have):
            self.errors.append(f"docs/manual/controls.txt explains '{name}' on {page}, which the app hasn't got")

    def shot(self, name, alt=""):
        self.used.add(name)
        if not os.path.exists(f"{WORK}/{name}.jpg"):
            self.errors.append(f"no picture '{name}' from the app")
        return f'<img src="{name}.jpg" alt="{html.escape(alt)}">'

    @staticmethod
    def same(page, names):
        """the line for a column's settings that work as others do (names is emptied)"""
        if not names:
            return []
        as_ = "as Scene 1" if page == "MIX" else "as Move 1" if page == "TRACK" else "as on the first screen, for the whole mix"
        row = f'<tr><td colspan="3"><b>{html.escape(", ".join(names))}</b>: {as_}.</td></tr>'
        names.clear()
        return [row]

    def controls(self, page, screen):
        """a screen's settings, a table for all its columns"""
        self.tables.add((page, screen))
        out, title, same = [], None, []
        for pg, scr, col, cell, name, rng, start in self.rows:
            if (pg, scr) != (page, screen):
                continue
            words = self.words.get((pg, name), "")
            if words.startswith("= "):   # as another setting does
                if (pg, words[2:]) not in self.words:
                    self.errors.append(f"controls.txt: '{name}' is as '{words[2:]}', which isn't on {pg}")
            col = re.sub(r" +", " ", col.replace(" %d", "")).strip()
            if col != title:
                out += self.same(page, same)
                title = col
                out.append(f'<tr class="col"><th colspan="3">{html.escape(col)}</th></tr>')
            if words.startswith("= "):
                same.append(cell or name)
                continue
            full = "" if cell in ("", name) else f'<span class="full">{html.escape(name)}</span>'
            rng = html.escape(rng).replace(" | ", " <i>/</i> ")
            if start:
                rng += f' <span class="start">[{html.escape(start.split(" (")[0].split("  ")[0])}]</span>'
            out.append(f'<tr><td class="cell">{html.escape(cell or name)}{full}</td>'
                       + (f'<td>{html.escape(words)}</td><td class="range">{rng}</td></tr>' if rng else
                            f'<td colspan="2">{html.escape(words)}</td></tr>'))
        out += self.same(page, same)
        if not out:
            self.errors.append(f"no settings on {page} screen {screen}")
        return ('<table class="controls"><thead><tr><th>Setting</th><th>What it does</th><th>Choices <span class="start">[at first]</span></th></tr></thead>'
                f'<tbody>{"".join(out)}</tbody></table>')

    def targets(self, kind):
        """the MIDI targets of a kind, the numbered ones once"""
        out = []
        for line in read(WORK + "/targets.txt").splitlines():
            k, name = line.split("\t")
            name = re.sub(r"\b(Track|track|Scene|scene) \d", r"\1 1-4", name)
            if (k == kind or (k == "setting" and kind == "action" and "1-4" in name)) and name not in out:
                out.append(name)
        return "<ul class=\"targets\">" + "".join(f"<li>{html.escape(n)}</li>" for n in out) + "</ul>"

    def fill(self, src):
        def one(m):
            what, *arg = m.group(1).split(None, 1)
            arg = arg[0] if arg else ""
            if what == "version":
                return self.version
            if what == "shot":
                name, _, alt = arg.partition(" ")
                return self.shot(name, alt)
            if what == "controls":
                return self.controls(*arg.split())
            if what == "targets":
                return self.targets(arg)
            self.errors.append("don't know {{" + m.group(1) + "}}")
            return ""
        return re.sub(r"\{\{(.*?)\}\}", one, src)

    def check(self, page):
        for s in sorted({(r[0], r[1]) for r in self.rows} - self.tables):
            self.errors.append("the settings of %s screen %s aren't in manual.html" % s)
        for f in sorted(glob.glob(WORK + "/*.jpg")):
            if os.path.basename(f)[:-4] not in self.used:
                self.errors.append(f"the picture {os.path.basename(f)} isn't in manual.html")
        # the README's Controls section and the button chart: the same buttons
        sect = read(ROOT + "/README.md").split("\n## Controls\n")[1].split("\n### ")[0]
        keys = lambda t: re.sub(r"\s+", " ", html.unescape(re.sub(r"<[^>]+>|\*\*", "", t))).strip()
        readme = {keys(r) for r in re.findall(r"^\| (.*?) \|", sect, re.M)} - {"Button", "Stick"}
        chart = page.split('id="buttons"')[1].split("</section>")[0]
        has = {keys(b) for b in re.findall(r"<tr><td>(.*?)</td>", chart)}
        for b in sorted(readme - has):
            self.errors.append(f"the button chart hasn't got '{b}', which the README's Controls have")
        for b in sorted(has - readme):
            self.errors.append(f"the button chart has '{b}', which the README's Controls haven't")
        if self.errors:
            die("the manual doesn't match this build (docs/manual/):\n  " + "\n  ".join(self.errors))


def chrome():
    for c in (os.environ.get("CHROME"), "google-chrome", "google-chrome-stable", "chromium", "chromium-browser",
              "/opt/pw-browsers/chromium"):
        if c and shutil.which(c):
            return shutil.which(c)
    die("no Chrome or Chromium found (set CHROME to one)")


def to_pdf(page, out):
    src = WORK + "/manual.html"
    with open(src, "w", encoding="utf-8") as f:
        f.write(page)
    if os.path.exists(out):
        os.remove(out)
    r = subprocess.run([chrome(), "--headless", "--no-sandbox", "--disable-gpu", "--no-pdf-header-footer",
                        "--generate-pdf-document-outline", f"--user-data-dir={WORK}/chrome",
                        f"--print-to-pdf={os.path.abspath(out)}", "file://" + src],
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, timeout=180)
    if r.returncode or not os.path.exists(out):
        die("Chrome made no PDF:\n" + r.stderr[-2000:])
    txt = subprocess.run(["pdftotext", "-layout", out, "-"], check=True, stdout=subprocess.PIPE, text=True).stdout
    return txt.split("\f")[:-1]


def main():
    app, version, out = sys.argv[1:4]
    run_app(app)
    m = Manual(version)
    page = m.fill(read(DOC + "/manual.html"))
    m.check(page)
    shutil.copy(DOC + "/manual.css", WORK)
    # the contents: each chapter's page, found in a first go
    heads = [(i, html.unescape(t)) for i, t in re.findall(r'<section id="(\w+)">\s*<h1>(.*?)</h1>', page)]
    toc = lambda nums: "".join(f'<li><a href="#{i}"><span>{html.escape(t)}</span><b>{nums.get(i, "00")}</b></a></li>' for i, t in heads)
    pages = to_pdf(page.replace("<!--contents-->", toc({})), out)
    nums = {}
    for i, t in heads:
        at = [n for n, p in enumerate(pages, 1) if n > 2 and re.search("^ *" + re.escape(t) + " *$", p, re.M)]
        if not at:
            die(f"can't find the page '{t}' is on")
        nums[i] = at[0]
    pages = to_pdf(page.replace("<!--contents-->", toc(nums)), out)
    chart = nums["buttons"]   # on one page, to print
    if "With the X/Y mix on: throw" not in pages[chart - 1]:
        die("the button chart doesn't fit on one page (docs/manual/manual.css, #buttons)")
    if f"Version {version}" not in pages[0]:
        die("the cover doesn't show the version")
    print(f"{out} ready: {len(pages)} pages, version {version}, {len(m.rows)} settings, {len(m.used)} pictures")


main()
