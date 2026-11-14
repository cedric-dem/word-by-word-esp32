"""Convert the plain-text books in books_txt/ into .wof files (Words Optimization Format), version 2.

A word is a run of non-whitespace characters, exactly as in the .txt (capitals and punctuation are kept:
"Prince," and "prince" are two different words), which is also how the ESP32 reader splits a .txt.

Each .wof file contains three lines:
    wof_version = 2
    words = le de je il , ...           the dictionary: every distinct word, separated by spaces,
                                        most frequent first; a word's id is its position (0 = first)
    book = "D6 f2 | p2 Db ..."          every word of the book as its base 62 id, separated by spaces;
                                        "|" marks the start of a chapter (a <New_Page> marker in the .txt)

Words never contain whitespace, so a space is a safe separator in the dictionary, and ids only use
base 62 digits (0-9, a-z, A-Z), so "|" can never be mistaken for an id.

Version 1 (older files) had "dictionary_short_ids = {word:id,...}", lowercase words without punctuation
and no chapters. The ESP32 reader still opens it.
"""

import json
from collections import Counter
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
TXT_BOOKS_DIR = SCRIPT_DIR / "books_txt"
WOF_BOOKS_DIR = SCRIPT_DIR / "books_wof"
WOF_EXTENSION = ".wof"
WOF_VERSION = 2
PAGE_BREAK_MARKER = "<New_Page>"   # Written by convert_epub_to_txt.py at the start of each chapter
CHAPTER_TOKEN = "|"                # Same marker in the book line of a .wof

# Base 62 digits, in order: 0-9 (values 0-9), a-z (10-35), A-Z (36-61).
BASE62_ALPHABET = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"


def split_into_tokens(text: str) -> list[str | None]:
    """Return every word of the text in reading order, with None where a chapter starts."""
    text = text.lstrip("﻿")  # UTF-8 byte order mark
    return [None if token == PAGE_BREAK_MARKER else token for token in text.split()]


def count_occurrences(words: list[str]) -> dict[str, int]:
    """Map each distinct word to how many times it appears."""
    return dict(Counter(words))


def assign_word_ids(word_counts: dict[str, int]) -> dict[str, int]:
    """Give each word a unique id: 0 for the most frequent, ties broken alphabetically."""
    words_by_frequency = sorted(word_counts, key=lambda word: (-word_counts[word], word))
    return {word: word_id for word_id, word in enumerate(words_by_frequency)}


def to_base62(number: int) -> str:
    """Write a non-negative integer in base 62 (0 -> "0", 61 -> "Z", 62 -> "10")."""
    base = len(BASE62_ALPHABET)
    digits = []
    while True:
        number, remainder = divmod(number, base)
        digits.append(BASE62_ALPHABET[remainder])
        if number == 0:
            return "".join(reversed(digits))


def encode_tokens(tokens: list[str | None], word_ids: dict[str, int]) -> str:
    """Replace every word with its base 62 id and every chapter start with "|", space-separated."""
    return " ".join(CHAPTER_TOKEN if token is None else to_base62(word_ids[token]) for token in tokens)


def write_wof_file(path: Path, word_ids: dict[str, int], encoded_text: str) -> None:
    words_in_id_order = sorted(word_ids, key=word_ids.get)
    with open(path, "w", encoding="utf-8", newline="\n") as wof_file:
        wof_file.write(f"wof_version = {WOF_VERSION}\n")
        wof_file.write(f"words = {' '.join(words_in_id_order)}\n")
        wof_file.write(f"book = {json.dumps(encoded_text)}\n")


def convert_book(txt_path: Path) -> Path:
    """Convert one .txt book into a .wof file and return the path of the written file."""
    tokens = split_into_tokens(txt_path.read_text(encoding="utf-8"))
    words = [token for token in tokens if token is not None]
    word_ids = assign_word_ids(count_occurrences(words))
    encoded_text = encode_tokens(tokens, word_ids)

    wof_path = WOF_BOOKS_DIR / f"{txt_path.stem}{WOF_EXTENSION}"
    write_wof_file(wof_path, word_ids, encoded_text)
    chapters = sum(1 for token in tokens if token is None)
    print(f"OK    {txt_path.name} -> {wof_path.name} "
          f"({len(words)} words, {len(word_ids)} unique, {chapters} chapter markers)")
    return wof_path


def main() -> None:
    WOF_BOOKS_DIR.mkdir(parents=True, exist_ok=True)
    txt_books = sorted(TXT_BOOKS_DIR.glob("*.txt"))

    for txt_path in txt_books:
        try:
            convert_book(txt_path)
        except Exception as error:
            print(f"ERROR {txt_path.name}: {error}")

    print(f"Done: {len(txt_books)} book(s) processed, output in {WOF_BOOKS_DIR}")


if __name__ == "__main__":
    main()
