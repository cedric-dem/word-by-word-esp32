"""Debug overview of every book in books_epub/, books_txt/ and books_wof/.

For each book (matched by file name, without extension) prints:
    - the size of the .epub, .txt and .wof files
    - the number of words in the .txt and in the .wof (counted the way the ESP32 reader counts them:
      a word is anything between whitespace, and the <New_Page> / "|" chapter markers are not words)
    - the expected reading time at READING_WPM words per minute

A "-" means the file is missing. The two word counts should be equal; a "!" flags a book where they differ
(for example a .wof made from an older .txt).
"""

import json
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
EPUB_DIR = SCRIPT_DIR / "books_epub"
TXT_DIR = SCRIPT_DIR / "books_txt"
WOF_DIR = SCRIPT_DIR / "books_wof"

READING_WPM = 300
PAGE_BREAK_MARKER = "<New_Page>"   # Chapter marker in a .txt
CHAPTER_TOKEN = "|"                # Chapter marker in the book line of a .wof
WOF_BOOK_PREFIX = "book = "


def count_txt_words(path: Path) -> int:
    text = path.read_text(encoding="utf-8").lstrip("﻿")
    return sum(1 for token in text.split() if token != PAGE_BREAK_MARKER)


def count_wof_words(path: Path) -> int:
    with open(path, encoding="utf-8") as wof_file:
        for line in wof_file:
            if line.startswith(WOF_BOOK_PREFIX):
                ids = json.loads(line[len(WOF_BOOK_PREFIX):])
                return sum(1 for token in ids.split() if token != CHAPTER_TOKEN)
    return 0


def format_size(path: Path) -> str:
    if not path.exists():
        return "-"
    size = path.stat().st_size
    if size >= 1024 * 1024:
        return f"{size / (1024 * 1024):.2f} MB"
    return f"{size / 1024:.0f} KB"


def format_count(count: int | None) -> str:
    return "-" if count is None else f"{count:,}".replace(",", " ")


def format_duration(words: int | None) -> str:
    if not words:
        return "-"
    minutes = round(words / READING_WPM)
    return f"{minutes // 60}h{minutes % 60:02d}"


def main() -> None:
    names = sorted({path.stem for folder in (EPUB_DIR, TXT_DIR, WOF_DIR)
                    for path in folder.glob("*") if path.suffix.lower() in (".epub", ".txt", ".wof")},
                   key=str.lower)

    header = ["Book", "epub", "txt", "wof", "txt words", "wof words", f"time @{READING_WPM}wpm"]
    rows = []
    total_words = 0
    for name in names:
        epub, txt, wof = EPUB_DIR / f"{name}.epub", TXT_DIR / f"{name}.txt", WOF_DIR / f"{name}.wof"
        txt_words = count_txt_words(txt) if txt.exists() else None
        wof_words = count_wof_words(wof) if wof.exists() else None
        words = txt_words if txt_words is not None else wof_words
        total_words += words or 0
        mismatch = " !" if txt_words is not None and wof_words is not None and txt_words != wof_words else ""
        rows.append([name, format_size(epub), format_size(txt), format_size(wof),
                     format_count(txt_words), format_count(wof_words) + mismatch, format_duration(words)])

    rows.append(["TOTAL", "", "", "", "", format_count(total_words), format_duration(total_words)])

    widths = [max(len(row[i]) for row in [header] + rows) for i in range(len(header))]
    widths[0] = min(widths[0], 50)

    def print_row(row: list[str]) -> None:
        name = row[0] if len(row[0]) <= widths[0] else row[0][:widths[0] - 1] + "~"
        cells = [name.ljust(widths[0])] + [cell.rjust(width) for cell, width in zip(row[1:], widths[1:])]
        print("  ".join(cells))

    print_row(header)
    print("  ".join("-" * width for width in widths))
    for row in rows[:-1]:
        print_row(row)
    print("  ".join("-" * width for width in widths))
    print_row(rows[-1])


if __name__ == "__main__":
    main()
