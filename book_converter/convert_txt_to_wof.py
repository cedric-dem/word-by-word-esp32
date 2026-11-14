import json
import os
import re
from collections import Counter
from pathlib import Path

SCRIPT_DIR = Path(os.path.dirname(os.path.abspath(__file__)))
BOOKS_TXT_FOLDER = SCRIPT_DIR / "books_txt"
BOOKS_DICT_FOLDER = SCRIPT_DIR / "books_wof"
NEW_PAGE_MARKER = "<New_Page>"

# A word = a run of letters (accented letters included), optionally joined by an
# apostrophe (don't, aujourd'hui). Digits, dots, commas, quotes, etc. are ignored.
WORD_PATTERN = re.compile(r"[^\W\d_]+(?:['’][^\W\d_]+)*")


def extract_words(text: str) -> list[str]:
    text = text.replace(NEW_PAGE_MARKER, " ")
    return [word.lower().replace("’", "'") for word in WORD_PATTERN.findall(text)]


def count_words(words: list[str]) -> dict[str, int]:
    # most_common() -> sorted from most to least frequent
    return dict(Counter(words).most_common())


def encode_book(words: list[str], dictionary_sorted: dict[str, int]) -> str:
    # Every word of the book, in order, replaced by its id in dictionary_sorted.
    return " ".join(str(dictionary_sorted[word]) for word in words)


def rank_words(dictionnary: dict[str, int]) -> dict[str, int]:
    # Sort by count descending, then alphabetically for equal counts,
    # and replace each count by its unique rank (0, 1, 2, ...).
    ordered = sorted(dictionnary.items(), key=lambda item: (-item[1], item[0]))
    return {word: rank for rank, (word, _count) in enumerate(ordered)}


def main():
    BOOKS_DICT_FOLDER.mkdir(parents=True, exist_ok=True)
    books = sorted(BOOKS_TXT_FOLDER.glob("*.txt"))

    for book in books:
        try:
            text = book.read_text(encoding="utf-8")
            words = extract_words(text)
            dictionnary = count_words(words)
            dictionary_sorted = rank_words(dictionnary)
            encoded_book = encode_book(words, dictionary_sorted)
            out_path = BOOKS_DICT_FOLDER / f"{book.stem}.wof"
            with open(out_path, "w", encoding="utf-8") as out_file:
                out_file.write("dictionary = ")
                out_file.write(json.dumps(dictionnary, ensure_ascii=False))
                out_file.write("\n")

                out_file.write("dictionary_sorted = ")
                out_file.write(json.dumps(dictionary_sorted, ensure_ascii=False))
                out_file.write("\n")

                out_file.write("book = ")
                out_file.write(json.dumps(encoded_book))
                out_file.write("\n")
            print(f"OK    {book.name} -> {out_path.name} ({len(dictionnary)} unique words)")
        except Exception as error:
            print(f"ERROR {book.name}: {error}")

    print(f"Done: {len(books)} book(s) processed, output in {BOOKS_DICT_FOLDER}")


if __name__ == "__main__":
    main()
