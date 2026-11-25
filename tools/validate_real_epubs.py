#!/usr/bin/env python3
"""Validates the C EPUB analyzer against real EPUBs using an independent oracle.

The oracle (this file) parses the OPF with ElementTree and the XHTML with
Python's html.parser, builds its own CFIs and its own "text before position",
and compares them with build/tests-epub/pbr_cli (the C analyzer).

Comparison key: text with ASCII whitespace removed -> (byte count, CRC-32).
Equality means no text after the position was included and nothing before it
was lost. A C refusal (error status) is never a mismatch, but it is counted and
listed. Real EPUBs are NOT stored in the repository (copyright).

usage: validate_real_epubs.py <cli> <epub> [<epub> ...]
"""
import posixpath
import re
import subprocess
import sys
import urllib.parse
import zlib
import xml.etree.ElementTree as ET
import zipfile
from html import unescape
from html.parser import HTMLParser

VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr"}
SKIP = {"head", "script", "style"}


class Node:
    def __init__(self, tag, attrs, parent):
        self.tag, self.attrs, self.parent = tag, dict(attrs), parent
        self.kids = []          # element children
        self.texts = [""]       # texts[k] = text after k element children


class Tree(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = None
        self.cur = None
        self.imgs = 0

    def handle_starttag(self, tag, attrs):
        if tag == "img" or tag == "image":
            self.imgs += 1
        if self.root is None:
            if tag != "html":
                return
            n = Node(tag, attrs, None)
            self.root = self.cur = n
            return
        n = Node(tag, attrs, self.cur)
        self.cur.kids.append(n)
        self.cur.texts.append("")
        if tag not in VOID:
            self.cur = n

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if tag not in VOID and self.cur is not None and self.cur.tag == tag and self.cur.parent is not None:
            self.cur = self.cur.parent

    def handle_endtag(self, tag):
        if self.cur is not None and self.cur.tag == tag and self.cur.parent is not None:
            self.cur = self.cur.parent

    def handle_data(self, data):
        if self.cur is not None:
            self.cur.texts[-1] += data.replace("\r\n", "\n").replace("\r", "\n")


def u16(s):
    return len(s.encode("utf-16-le")) // 2


def prefix_u16(s, n):
    b = s.encode("utf-16-le")[: n * 2]
    return b.decode("utf-16-le")


def events(root):
    """Document-order events: ('el', node, skipped) and ('tx', node, k, text, skipped)."""
    out = []

    def walk(n, skipped):
        sk = skipped or n.tag in SKIP
        out.append(("el", n, skipped))
        out.append(("tx", n, 0, n.texts[0], sk))
        for i, c in enumerate(n.kids):
            walk(c, sk)
            out.append(("tx", n, i + 1, n.texts[i + 1], sk))

    walk(root, False)
    return out


def doc_text_all(root):
    return "".join(e[3] for e in events(root) if e[0] == "tx" and not e[4])


def doc_text_before(root, target):
    """target: ('el', node) or ('tx', node, k, off)"""
    buf = []
    for e in events(root):
        if target[0] == "el" and e[0] == "el" and e[1] is target[1]:
            return "".join(buf)
        if e[0] == "tx":
            if target[0] == "tx" and e[1] is target[1] and e[2] == target[2]:
                if not e[4]:
                    buf.append(prefix_u16(e[3], target[3]))
                return "".join(buf)
            if not e[4]:
                buf.append(e[3])
    raise RuntimeError("target not reached")


def path_of(node):
    steps = []
    while node.parent is not None:
        steps.append(2 * (node.parent.kids.index(node) + 1))
        node = node.parent
    return "".join("/%d" % s for s in reversed(steps))


def strip_ws(s):
    return re.sub(r"[ \t\n\r\f]", "", s)


def fnv(s):
    b = s.encode("utf-8")
    return len(b), zlib.crc32(b)


def key(s):
    return fnv(strip_ws(s))


def local(tag):
    return tag.rsplit("}", 1)[-1]


def load_book(path):
    z = zipfile.ZipFile(path)
    cont = ET.fromstring(z.read("META-INF/container.xml"))
    opf_path = next(e.get("full-path") for e in cont.iter() if local(e.tag) == "rootfile")
    opf = ET.fromstring(z.read(opf_path))
    base = posixpath.dirname(opf_path)
    kids = list(opf)
    spine_idx = next(i for i, e in enumerate(kids) if local(e.tag) == "spine")
    manifest = {}
    for e in opf.iter():
        if local(e.tag) == "item":
            manifest[e.get("id")] = (e.get("href"), e.get("media-type"))
    items = []
    for e in kids[spine_idx]:
        if local(e.tag) != "itemref":
            continue
        href, mt = manifest[e.get("idref")]
        p = posixpath.normpath(posixpath.join(base, urllib.parse.unquote(href.split("#")[0])))
        items.append(dict(idref=e.get("idref"), href=p, mt=mt, linear=e.get("linear") != "no"))
    return z, opf_path, 2 * (spine_idx + 1), items


def pick(seq, n):
    if len(seq) <= n:
        return list(seq)
    step = len(seq) / n
    return [seq[int(i * step)] for i in range(n)] + [seq[-1]]


def run_cli(cli, mode, epub, lines=None):
    r = subprocess.run([cli, mode, epub], input="\n".join(lines or []) + "\n", capture_output=True, text=True)
    return r.stdout.strip().split("\n"), r.returncode


def main():
    cli = sys.argv[1]
    total_fail = 0
    for epub in sys.argv[2:]:
        name = epub.replace("\\", "/").split("/")[-1]
        print("=" * 70)
        print(name)
        z, opf_path, spine_step, items = load_book(epub)
        out, rc = run_cli(cli, "spine", epub)
        if rc != 0:
            print("  OPEN FAILED:", out)
            total_fail += 1
            continue
        c_items = [l.split("\t") for l in out[1:]]
        order_ok = [(c[2], c[1] == "1") for c in c_items] == [(i["href"], i["linear"]) for i in items]
        print("  OPF %s, spine step /%d, %d itemrefs (%d non-linear); reading order == oracle: %s"
              % (opf_path, spine_step, len(items), sum(not i["linear"] for i in items), order_ok))
        if not order_ok:
            total_fail += 1

        # Parse every spine doc with the oracle
        trees = []
        imgs = notes = emptychunks = 0
        for it in items:
            t = Tree()
            try:
                data = z.read(it["href"]).decode("utf-8")
                t.feed(data)
                t.close()
            except Exception as ex:
                print("  oracle cannot parse", it["href"], ex)
                t.root = None
            trees.append(t)
            imgs += t.imgs
            if t.root is not None:
                notes += len(re.findall(r'epub:type="(?:footnote|endnote|noteref|rearnote)"|role="doc-(?:footnote|endnote|noteref)"', data))
        print("  <img>/<image> in spine: %d, note markers: %d" % (imgs, notes))

        # Cumulative expected text of previous linear documents (as ordered key pieces)
        prev_text = []
        cases = []  # (cfi, expected_text or None, expected_error, label)
        for si, (it, t) in enumerate(zip(items, trees)):
            if t.root is None:
                continue
            base = "/6/%d!" % (2 * (si + 1)) if False else "/%d/%d!" % (spine_step, 2 * (si + 1))
            before = "".join(prev_text)
            cases.append((base, before, None, "chapter-start %s" % it["href"]))
            ev = events(t.root)
            els = [e[1] for e in ev if e[0] == "el" and e[1] is not t.root and not e[2]]
            txs = [e for e in ev if e[0] == "tx" and not e[4] and e[3].strip()]
            for n in pick(els, int(__import__("os").environ.get("PBR_EL", "12"))):
                exp = before + doc_text_before(t.root, ("el", n))
                cases.append((base + path_of(n), exp, None, "element %s%s" % (it["href"], path_of(n))))
            for e in pick(txs, int(__import__("os").environ.get("PBR_TX", "15"))):
                n, k, s = e[1], e[2], e[3]
                tl = u16(s)
                offs = sorted({0, tl // 2, tl})
                for o in offs:
                    pre = prefix_u16(s, o)
                    if o and o < tl and len(prefix_u16(s, o + 1)) == len(pre):
                        continue  # would split a surrogate pair
                    p = path_of(n) + "/%d:%d" % (2 * k + 1, o)
                    exp = before + doc_text_before(t.root, ("tx", n, k, o))
                    cases.append((base + p, exp, None, "text %s%s" % (it["href"], p)))
            for e in [x for x in ev if x[0] == "tx" and x[4] and x[3].strip()][:2]:
                p = path_of(e[1]) + "/%d:0" % (2 * e[2] + 1)
                cases.append((base + p, None, "not-content", "head/script/style %s%s" % (it["href"], p)))
            if it["linear"]:
                prev_text.append(doc_text_all(t.root))

        res, rc = run_cli(cli, "before", epub, ["pbr:/webkit?##epubcfi(%s)" % c[0] for c in cases])
        ok = refused = bad = 0
        refusals = {}
        for c, r in zip(cases, res):
            st, ln, h = r.split("\t")
            if c[2]:
                if st == "ok":
                    bad += 1
                    print("  MISMATCH (expected refusal, got text):", c[3])
                else:
                    ok += 1
                continue
            if st != "ok":
                refused += 1
                refusals.setdefault(st, []).append(c[3])
                continue
            if key(c[1]) == (int(ln), int(h)):
                ok += 1
            else:
                bad += 1
                print("  MISMATCH:", c[3], "oracle", key(c[1])[0], "bytes vs C", ln, "bytes")
        print("  positions checked: %d  exact match: %d  safe refusals: %d  MISMATCHES: %d" % (len(cases), ok, refused, bad))
        for st, lst in refusals.items():
            print("   refusal %s x%d, e.g. %s" % (st, len(lst), lst[0]))
        total_fail += bad
    print("=" * 70)
    print("TOTAL MISMATCHES:", total_fail)
    return 1 if total_fail else 0


if __name__ == "__main__":
    sys.exit(main())
