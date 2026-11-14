"""Convert the plain-text books in books_txt/ into .wof files (Words Optimization Format).

Each .wof file contains four lines:
    dictionary = {word: occurrence_count, ...}       most frequent words first
    dictionary_sorted = {word: word_id, ...}         id 0 = most frequent word
    dictionary_short_ids = {word: short_id, ...}     same ids as dictionary_sorted, written in base 62
    book = "short_id short_id ..."                   every word of the book, replaced by its base 62 id
"""

import json
import re
from collections import Counter
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
TXT_BOOKS_DIR = SCRIPT_DIR / "books_txt"
WOF_BOOKS_DIR = SCRIPT_DIR / "books_wof"
WOF_EXTENSION = ".wof"
PAGE_BREAK_MARKER = "<New_Page>"

# Base 62 digits, in order: 0-9 (values 0-9), a-z (10-35), A-Z (36-61).
BASE62_ALPHABET = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"

# A word = a run of letters (accented letters included), optionally joined by an
# apostrophe (don't, aujourd'hui). Digits, dots, commas, quotes, etc. are ignored.
WORD_REGEX = re.compile(r"[^\W\d_]+(?:['’][^\W\d_]+)*")


def split_into_words(text: str) -> list[str]:
    """Return every word of the text, in reading order, lowercased, with curly apostrophes normalised."""
    text = text.replace(PAGE_BREAK_MARKER, " ")
    return [word.lower().replace("’", "'") for word in WORD_REGEX.findall(text)]


def count_occurrences(words: list[str]) -> dict[str, int]:
    """Map each distinct word to how many times it appears, most frequent first."""
    return dict(Counter(words).most_common())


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


def to_short_ids(word_ids: dict[str, int]) -> dict[str, str]:
    """Same mapping as word_ids, but with every id written in base 62."""
    return {word: to_base62(word_id) for word, word_id in word_ids.items()}


def format_dictionary(dictionary: dict[str, int | str]) -> str:
    """Write a dictionary without quotes or spaces: {night:29,her:2a}.

    Safe because words only contain letters and apostrophes, and ids only letters and digits,
    so they can never contain the ":" or "," separators.
    """
    return "{" + ",".join(f"{word}:{value}" for word, value in dictionary.items()) + "}"


def encode_words(words: list[str], word_ids: dict[str, int]) -> str:
    """Replace every word with its base 62 id, space-separated."""
    return " ".join(to_base62(word_ids[word]) for word in words)


def write_wof_file(path: Path, word_counts: dict[str, int], word_ids: dict[str, int], encoded_text: str) -> None:
    with open(path, "w", encoding="utf-8") as wof_file:
        #wof_file.write(f"dictionary = {format_dictionary(word_counts)}\n")
        #wof_file.write(f"dictionary_sorted = {format_dictionary(word_ids)}\n")
        wof_file.write(f"dictionary_short_ids = {format_dictionary(to_short_ids(word_ids))}\n")
        wof_file.write(f"book = {json.dumps(encoded_text)}\n")


def convert_book(txt_path: Path) -> Path:
    """Convert one .txt book into a .wof file and return the path of the written file."""
    words = split_into_words(txt_path.read_text(encoding="utf-8"))
    word_counts = count_occurrences(words)
    word_ids = assign_word_ids(word_counts)
    encoded_text = encode_words(words, word_ids)

    wof_path = WOF_BOOKS_DIR / f"{txt_path.stem}{WOF_EXTENSION}"
    write_wof_file(wof_path, word_counts, word_ids, encoded_text)
    print(f"OK    {txt_path.name} -> {wof_path.name} ({len(word_counts)} unique words)")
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
