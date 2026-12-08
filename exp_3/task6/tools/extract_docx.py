#!/usr/bin/env python3
"""Extract paragraphs and tables from a .docx using zip + XML (no python-docx)."""
import sys
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

W = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
A = "{http://schemas.openxmlformats.org/drawingml/2006/main}"


def para_text(p):
    parts = []
    for node in p.iter():
        if node.tag == W + "t":
            parts.append(node.text or "")
        elif node.tag == W + "tab":
            parts.append("\t")
        elif node.tag == W + "br":
            parts.append("\n")
    return "".join(parts)


def cell_text(tc):
    lines = []
    for p in tc.findall(W + "p"):
        lines.append(para_text(p))
    for tbl in tc.findall(W + "tbl"):
        for tr in tbl.findall(W + "tr"):
            lines.append(" | ".join(cell_text(t) for t in tr.findall(W + "tc")))
    return "\n".join(lines)


def walk(body):
    out = []
    for child in body:
        tag = child.tag
        if tag == W + "p":
            style = ""
            ppr = child.find(W + "pPr")
            if ppr is not None:
                ps = ppr.find(W + "pStyle")
                if ps is not None:
                    style = ps.get(W + "val", "")
            txt = para_text(child)
            if txt.strip():
                out.append(("P", style, txt))
            elif child.find(".//" + W + "drawing") is not None:
                out.append(("IMG", style, ""))
        elif tag == W + "tbl":
            rows = []
            for tr in child.findall(W + "tr"):
                cells = [cell_text(tc).strip() for tc in tr.findall(W + "tc")]
                rows.append(cells)
            out.append(("TBL", "", rows))
    return out


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    path = Path(sys.argv[1])
    with zipfile.ZipFile(path) as z:
        root = ET.fromstring(z.read("word/document.xml"))
        body = root.find(W + "body")
        items = walk(body)
    for kind, style, val in items:
        if kind == "P":
            print(f"[{style}] {val}" if style else val)
        elif kind == "IMG":
            print("[[IMAGE]]")
        else:
            print("[[TABLE]]")
            for row in val:
                print(" || ".join(row))
            print("[[/TABLE]]")


if __name__ == "__main__":
    main()
