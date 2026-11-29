#!/usr/bin/env python3
"""把 docs/用户手册.md 转成可直接双击阅读的 docs/用户手册.html。

不依赖任何第三方库：python tools/build_manual_html.py
只支持本手册用到的 Markdown 子集（标题、段落、表格、列表、代码块、引用、图片、行内格式）。
改完 .md 后重新运行一次即可。
"""
from __future__ import annotations

import html
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MD_PATH = ROOT / "docs" / "用户手册.md"
OUT_PATH = ROOT / "docs" / "用户手册.html"


def inline(text: str) -> str:
    """转义 HTML，并处理行内代码、粗体、链接、图片。"""
    image = re.fullmatch(r"!\[([^\]]*)\]\(([^)]+)\)", text.strip())
    if image:
        alt, src = image.group(1), image.group(2)
        return f'<img src="{html.escape(src)}" alt="{html.escape(alt)}">'

    # 先把行内代码换成占位符，避免 ** 被代码切断、也避免代码内容被二次处理
    codes: list[str] = []

    def stash(match: re.Match[str]) -> str:
        codes.append("<code>" + html.escape(match.group(1)) + "</code>")
        return f"\x00{len(codes) - 1}\x00"

    text = re.sub(r"`([^`]+)`", stash, text)
    text = html.escape(text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', text)
    for idx, code in enumerate(codes):
        text = text.replace(f"\x00{idx}\x00", code)
    return text


def split_row(line: str) -> list[str]:
    """按 | 拆分表格行（忽略首尾竖线）。"""
    line = line.strip()
    if line.startswith("|"):
        line = line[1:]
    if line.endswith("|"):
        line = line[:-1]
    return [c.strip() for c in line.split("|")]


def is_table_start(lines: list[str], i: int) -> bool:
    if not lines[i].lstrip().startswith("|") or i + 1 >= len(lines):
        return False
    return bool(re.fullmatch(r"\s*\|?[\s:|-]+\|?\s*", lines[i + 1]))


class Doc:
    def __init__(self) -> None:
        self.toc: list[tuple[int, str, str]] = []
        self.n = 0
        self.title = "用户手册"

    def heading(self, level: int, text: str) -> str:
        self.n += 1
        ident = f"sec-{self.n}"
        if level == 1:
            self.title = re.sub(r"<[^>]+>", "", text)
        if level in (2, 3):
            self.toc.append((level, text, ident))
        return f'<h{level} id="{ident}">{inline(text)}</h{level}>'

    def render(self, source: str) -> str:
        lines = source.splitlines()
        out: list[str] = []
        i = 0

        while i < len(lines):
            line = lines[i]
            stripped = line.strip()

            if not stripped:
                i += 1
                continue

            # 代码块
            fence = re.match(r"^```(\w*)\s*$", stripped)
            if fence:
                lang = fence.group(1)
                i += 1
                body: list[str] = []
                while i < len(lines) and not lines[i].strip().startswith("```"):
                    body.append(lines[i])
                    i += 1
                i += 1
                cls = f' class="language-{lang}"' if lang else ""
                out.append(f"<pre><code{cls}>" + html.escape("\n".join(body)) + "</code></pre>")
                continue

            # 标题
            head = re.match(r"^(#{1,4})\s+(.*)$", stripped)
            if head:
                out.append(self.heading(len(head.group(1)), head.group(2).strip()))
                i += 1
                continue

            # 分隔线
            if re.fullmatch(r"-{3,}", stripped):
                out.append("<hr>")
                i += 1
                continue

            # 表格
            if is_table_start(lines, i):
                header = split_row(lines[i])
                i += 2
                rows: list[list[str]] = []
                while i < len(lines) and lines[i].lstrip().startswith("|"):
                    rows.append(split_row(lines[i]))
                    i += 1
                cell = "".join(f"<th>{inline(c)}</th>" for c in header)
                html_rows = []
                for row in rows:
                    html_rows.append(
                        "<tr>" + "".join(f"<td>{inline(c)}</td>" for c in row) + "</tr>"
                    )
                out.append(
                    "<table><thead><tr>" + cell + "</tr></thead><tbody>"
                    + "".join(html_rows) + "</tbody></table>"
                )
                continue

            # 引用块
            if stripped.startswith(">"):
                buf: list[str] = []
                while i < len(lines) and lines[i].strip().startswith(">"):
                    buf.append(re.sub(r"^\s*>\s?", "", lines[i]))
                    i += 1
                out.append("<blockquote><p>" + inline(" ".join(buf)) + "</p></blockquote>")
                continue

            # 无序列表
            if re.match(r"^[-*]\s+", stripped):
                items: list[str] = []
                while i < len(lines) and re.match(r"^[-*]\s+", lines[i].strip()):
                    items.append(re.sub(r"^[-*]\s+", "", lines[i].strip()))
                    i += 1
                out.append("<ul>" + "".join(f"<li>{inline(x)}</li>" for x in items) + "</ul>")
                continue

            # 有序列表
            if re.match(r"^\d+\.\s+", stripped):
                items = []
                while i < len(lines) and re.match(r"^\d+\.\s+", lines[i].strip()):
                    items.append(re.sub(r"^\d+\.\s+", "", lines[i].strip()))
                    i += 1
                out.append("<ol>" + "".join(f"<li>{inline(x)}</li>" for x in items) + "</ol>")
                continue

            # 段落
            buf = []
            while i < len(lines):
                s = lines[i].strip()
                if not s or s.startswith("```") or s.startswith(">") or s.startswith("#"):
                    break
                if s.startswith("|") or re.fullmatch(r"-{3,}", s):
                    break
                if re.match(r"^[-*]\s+", s) or re.match(r"^\d+\.\s+", s):
                    break
                buf.append(s)
                i += 1
            out.append("<p>" + inline(" ".join(buf)) + "</p>")

        return "\n".join(out)

    def toc_html(self) -> str:
        if not self.toc:
            return ""
        items = []
        for level, text, ident in self.toc:
            cls = "toc-l2" if level == 2 else "toc-l3"
            items.append(f'<li class="{cls}"><a href="#{ident}">{inline(text)}</a></li>')
        return (
            '<nav class="toc"><div class="toc-title">目录</div><ol>'
            + "".join(items)
            + "</ol></nav>"
        )


CSS = """
:root{--bg:#070707;--card:#0b0b0b;--line:#1e1e1e;--fg:#e9e9e9;--dim:#9a9a9a;--green:#39ff14;}
*{box-sizing:border-box}
html{scroll-behavior:smooth}
body{margin:0;background:var(--bg);color:var(--fg);
  font:16px/1.8 -apple-system,"Segoe UI","Microsoft YaHei","PingFang SC","Noto Sans SC",sans-serif;}
main{max-width:880px;margin:0 auto;padding:48px 22px 96px;}
h1{font-size:34px;line-height:1.35;margin:0 0 10px;color:#fff;letter-spacing:.5px;}
h1::after{content:"";display:block;width:72px;height:3px;background:var(--green);margin-top:16px;}
h2{font-size:24px;margin:52px 0 14px;padding-bottom:8px;border-bottom:1px solid var(--line);
  color:#fff;scroll-margin-top:24px;}
h3{font-size:18px;margin:30px 0 10px;color:#d6ffcc;scroll-margin-top:24px;}
h4{font-size:16px;margin:22px 0 8px;color:#c9c9c9;}
p{margin:12px 0;}
strong{color:#fff;}
a{color:var(--green);text-decoration:none;}
a:hover{text-decoration:underline;}
code{font-family:Consolas,"Cascadia Mono",monospace;font-size:14px;color:#a8ff8a;
  background:#141414;border:1px solid #262626;border-radius:4px;padding:1px 5px;}
pre{background:#0a0a0a;border:1px solid #1f1f1f;border-left:3px solid var(--green);
  border-radius:6px;padding:14px 16px;overflow-x:auto;margin:16px 0;}
pre code{background:none;border:0;padding:0;color:#d7d7d7;font-size:13.5px;line-height:1.65;}
blockquote{margin:18px 0;padding:12px 18px;background:#0c120a;border-left:3px solid var(--green);
  border-radius:0 6px 6px 0;color:#cfcfcf;}
blockquote p{margin:4px 0;}
table{width:100%;border-collapse:collapse;margin:16px 0;font-size:14.5px;}
th{background:#0d1a0a;color:var(--green);font-weight:600;text-align:left;padding:8px 10px;border:1px solid #232323;}
td{padding:8px 10px;border:1px solid #1c1c1c;vertical-align:top;}
tbody tr:nth-child(even){background:#0c0c0c;}
ul,ol{margin:12px 0;padding-left:26px;}
li{margin:5px 0;}
hr{border:0;height:1px;background:var(--line);margin:44px 0;}
img{display:block;max-width:100%;height:auto;margin:18px auto;border:1px solid #222;border-radius:8px;}
.toc{background:var(--card);border:1px solid #232323;border-radius:10px;padding:18px 22px;margin:28px 0 8px;}
.toc-title{color:var(--green);font-weight:700;letter-spacing:2px;margin-bottom:8px;}
.toc ol{columns:2;column-gap:34px;list-style:none;padding-left:0;margin:0;font-size:14.5px;}
.toc li{margin:4px 0;break-inside:avoid;}
.toc .toc-l3{font-size:13px;color:var(--dim);padding-left:16px;}
.toc a{color:#dcdcdc;}
.toc a:hover{color:var(--green);}
footer{max-width:880px;margin:0 auto;padding:20px 22px 60px;color:#666;font-size:13px;
  border-top:1px solid var(--line);}
.totop{position:fixed;right:18px;bottom:18px;background:#0d0d0d;border:1px solid var(--green);
  color:var(--green);border-radius:50%;width:40px;height:40px;line-height:38px;text-align:center;
  font-size:18px;opacity:.75;}
.totop:hover{opacity:1;text-decoration:none;}
@media (max-width:640px){
  body{font-size:15px;}
  h1{font-size:27px;} h2{font-size:21px;}
  .toc ol{columns:1;}
  main{padding:28px 16px 72px;}
}
@media print{
  body{background:#fff;color:#111;font-size:12pt;}
  main{max-width:none;padding:0;}
  h2{border-color:#ccc;color:#000;} h3,h4{color:#000;}
  a{color:#000;} code{color:#000;background:#f2f2f2;border-color:#ddd;}
  pre{background:#f7f7f7;border-color:#ddd;} pre code{color:#111;}
  blockquote{background:#f7f7f7;border-color:#999;color:#333;}
  th{background:#eee;color:#000;} td,th{border-color:#ccc;}
  tbody tr:nth-child(even){background:#fafafa;}
  .toc{display:none;} .totop{display:none;}
}
"""

INDEX = """<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<style>{css}</style>
</head>
<body id="top">
<main>
{body}
</main>
<footer>
  本页由 <code>docs/用户手册.md</code> 自动生成：修改 Markdown 后运行
  <code>python tools/build_manual_html.py</code> 重新生成。<br>
  项目：ESP-NOW 对讲机 v1.0.0 · MIT License
</footer>
<a class="totop" href="#top" title="回到顶部">↑</a>
</body>
</html>
"""


def main() -> int:
    if not MD_PATH.exists():
        print(f"[错误] 找不到 {MD_PATH}", file=sys.stderr)
        return 1

    md = MD_PATH.read_text(encoding="utf-8")
    doc = Doc()
    body = doc.render(md)
    toc = doc.toc_html()

    # 目录插在第一个二级标题之前
    first_h2 = body.find("<h2")
    if first_h2 >= 0 and toc:
        body = body[:first_h2] + toc + "\n" + body[first_h2:]
    elif toc:
        body = toc + "\n" + body

    page = INDEX.format(title=html.escape(doc.title), css=CSS, body=body)
    OUT_PATH.write_text(page, encoding="utf-8")
    print(f"[OK] {OUT_PATH}  ({len(page) // 1024} KB, {len(doc.toc)} 个目录项)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
