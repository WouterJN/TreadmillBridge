#!/usr/bin/env python3
"""Lists texts of the web pages that have no translation in web/i18n/<lang>.json.

    python3 scripts/check_i18n.py de

The keys are the English texts. Texts built by the page script (T('...')) are found too; numbers, units and
names that stay the same in every language may be missing on purpose."""
import json, os, re, sys
from html.parser import HTMLParser

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SAME = {"Treadmill Bridge", "Home Assistant", "HA", "Wi-Fi", "km/h", "km", "/km", "kcal", "bpm", "STOP", "min", "MET",
        "kcal/h", "FitShow", "admin", "/update", "English", "Nederlands", "Deutsch", "Español",
        "Italiano", "Polski", "Português (Portugal)", "Português (Brasil)", "aa:bb:cc:dd:ee:ff"}


class Texts(HTMLParser):
    def __init__(self):
        super().__init__()
        self.out, self.skip = [], 0

    def handle_starttag(self, tag, attrs):
        if tag in ("script", "style"):
            self.skip += 1
        for k, v in attrs:
            if k in ("placeholder", "title", "aria-label") and v:
                self.out.append(v)

    def handle_endtag(self, tag):
        if tag in ("script", "style"):
            self.skip -= 1

    def handle_data(self, d):
        d = " ".join(d.split())
        if not self.skip and re.search("[A-Za-z]{2}", d):
            self.out.append(d)


def texts(page):
    src = open(os.path.join(ROOT, "web", page), encoding="utf-8").read()
    p = Texts()
    p.feed(src)
    js = "\n".join(re.findall(r"<script>(.*?)</script>", src, re.S))
    p.out += [m.replace("\\'", "'") for m in re.findall(r"\bT\('((?:[^'\\]|\\.)+)'", js)]
    return p.out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    lang = sys.argv[1]
    path = os.path.join(ROOT, "web", "i18n", lang + ".json")
    have = json.load(open(path, encoding="utf-8")) if os.path.exists(path) else {}
    ref = json.load(open(os.path.join(ROOT, "web", "i18n", "nl.json"), encoding="utf-8"))
    want = dict.fromkeys(texts("index.html") + texts("setup.html") + list(ref))
    missing = [k for k in want if k not in have and k not in SAME and re.search("[A-Za-z]", k) and not re.match(r"^\d+ min$|^[\d,]+$", k)]
    for k in missing:
        print(json.dumps(k, ensure_ascii=False))
    print("%d of %d texts translated, %d missing" % (len(want) - len(missing), len(want), len(missing)), file=sys.stderr)


main()
