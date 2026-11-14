# word-by-word-esp32

The goal is a word-by-word reader running on an ESP32. Books are shown one
word at a time in the middle of a small screen, at an adjustable speed.

Current hardware: **ideaspark ESP32** with its built-in **0.96" SSD1306 OLED** (128x64, I2C).

```
word-by-word-esp32/
├── app__project/final_project/   Arduino sketch to flash on the ESP32
│   ├── final_project.ino
│   └── data/                     books (.txt / .wof) uploaded to the ESP32's flash (LittleFS)
└── book_converter/               Python scripts: epub -> txt -> wof, and a debug overview
    ├── books_epub/
    ├── books_txt/
    ├── books_wof/
    ├── convert_epub_to_txt.py
    ├── convert_txt_to_wof.py
    └── debug_books.py
```

## book converter

Converts epub files to text files, then to "optimized" text files (words are given an id, to avoid redundant data, as
an ESP32 usually has 4 MB of flash).

### phase 1 : convert epub file to txt file

`convert_epub_to_txt.py` reads every `.epub` in `books_epub/` and writes the raw text to `books_txt/`.

- One chapter of the epub (one item of its spine) = one "page".
- Each chapter starts with a `<New_Page>` marker on its own line. The reader uses it for the previous/next chapter
  buttons and never shows it on screen.

```bash
python book_converter/convert_epub_to_txt.py
```

### phase 2 : optimization of the files using dictionary

`convert_txt_to_wof.py` turns every `.txt` in `books_txt/` into a `.wof` file (Words Optimization Format) in
`books_wof/`: each distinct word gets an id (most frequent word = id 0, written in base 62), and the book is stored as a
list of ids.

```bash
python book_converter/convert_txt_to_wof.py
```

A `.wof` file has two lines:

```
words = – de le un les la petit à je ne ! et Je : pas ...
book = "nr hV lX nt xz lA 1 ne mx cV mW lf | 2f cm 3T ..."
```

- `words`: the dictionary, every distinct word separated by a space, most frequent first. A word's id is its
  position (0 = first).
- `book`: every word of the book as its base 62 id. `|` marks the start of a chapter (a `<New_Page>` in the `.txt`).
- A word is exactly as in the `.txt` (anything between spaces, capitals and punctuation kept), so a `.wof` reads
  the same as its `.txt`: same words, same punctuation pauses, same chapters.

On the 28 books, a `.wof` is on average **67%** of the size of its `.txt` (58% for La bible, 90% for very short
books, where the dictionary is a big part of the file).

### debug

`debug_books.py` prints a table with, for each book: the `.epub`, `.txt` and `.wof` file sizes, the number of words
in the `.txt` and in the `.wof` (counted like the ESP32 does; a `!` flags a book where they differ) and the expected
reading time at 300 wpm. That time is a minimum: on the ESP32, long words and words followed by punctuation stay on
screen longer.

```bash
python book_converter/debug_books.py
```

## arduino ide project

Project to flash on the ESP32: `app__project/final_project/final_project.ino`.

Required:

- Arduino IDE 2 with the **esp32** board package (board: *ESP32 Dev Module*, default partition scheme)
- the **U8g2** library (screen)
- the **arduino-littlefs-upload** plugin, to upload the books

### physical

#### screen

The OLED is wired on the board itself: SDA = GPIO 21, SCL = GPIO 22. It is rotated 180° in the code (`U8G2_R2`).
**GPIO 21 and 22 must never be used for buttons.**

#### buttons

Each button goes between its GPIO and **GND** (the internal pull-ups are enabled, a button reads LOW when pressed).

| Pin | In a menu | While reading |
|---|---|---|
| 0 (BOOT) | OK: apply / click the selection | play / pause |
| 26 | move up | jump 10 words forward |
| 25 | move down | jump 10 words back |
| 12 | back to the previous screen (nothing in the main menu) | back to the Books list (position is kept) |
| 14 | — | previous chapter |
| 15 | — | next chapter |
| 18 | — | slower (−25 wpm) |
| 19 | — | faster (+25 wpm) |
| 13 | — | switch the bottom display: focus → speed → book progress → page progress → total book progress → battery |

### software

C++ code (Arduino), one sketch: `final_project.ino`.

#### screens

- **Main menu**: Books, Options (title "MAIN MENU" in the yellow band at the bottom)
- **Books**: every `.txt` and `.wof` file found in the flash (up to 30; `.wof` books end with "(wof)"), plus a
  built-in sample book. 4 books are visible at a time and the list scrolls; an error such as "Can't read file/empty"
  replaces the title in the yellow band
- **Options**: theme (Dark / Light = inverted screen), language (EN / FR / ES)

On these menu screens the choices are in the blue area and the page title is in the yellow band at the bottom.

- **Reading**: the current word, centred in the blue area (smaller font for long words). There is no pause
  indicator: when paused, the word simply stays on screen. The yellow band at the
  bottom depends on the display mode, switched with pin 13. Every bar's text is left-aligned, in the same narrow
  font (`u8g2_font_squeezed_r7_tr`) so the longest labels still fit:
  - **focus mode** (default): nothing
  - **speed indication**: a bar showing the reading speed (empty = 100 wpm, half = 300 wpm, full = 500 wpm),
    with the text `WPM : 300wpm` written in negative on it
  - **book progression**: a bar showing the current page out of the number of pages, with the text
    `Page 27/125` written in negative on it. A page is one chapter of the epub (one `<New_Page>` marker in a
    `.txt`, one `|` in a `.wof`); the built-in sample is a single page.
  - **page progression**: a bar showing the current word out of the number of words in the current page, with
    the text `Page words : 2 734 / 12 745` written in negative on it
  - **total book progression**: a bar showing the current word out of the number of words in the whole book, with
    the text `Book words : 9 529 / 15 053` written in negative on it
  - **battery**: a bar showing the battery level, with the text `Battery : 42%` written in negative on it. For now
    `getBatteryPercentage()` is a mock that always returns 42.

#### reading speed

- Base speed 300 wpm, adjustable from 100 to 500 wpm in steps of 25 wpm (reset to 300 at power-on).
- Longer words stay on screen a bit longer (+5% per letter after the 5th).
- A word ending with `,` `;` `:` stays 1.5× longer, one ending with `.` `!` `?` stays 2× longer.

#### books on the ESP32

Books are `.txt` or `.wof` files (UTF-8, accents like é à ç are shown) stored in the ESP32's flash with LittleFS.
They are never loaded fully in RAM: when a book is opened, the code indexes it (position of every 64th word and of
every chapter), then reads the words from the file 64 at a time.

For a `.wof`, the dictionary also stays in the file: the code keeps the position of every 16th dictionary entry
(about 12 KB of RAM for the biggest dictionary, La bible: 47 012 words) and reads each word from the file when
needed. Measured on the board: Frankenstein (241 625 words, 34 954-word dictionary) is indexed in about 0.6 s, and
each batch of 64 words takes up to ~130 ms to read.

To check the decoding, set `#define SELFTEST_BOOKS 1` in the sketch: at boot it prints the first words of every
book on the Serial Monitor.

Reopening the book you were reading resumes where you left off (until the board restarts).

Space for books: **1.4 MB** (default partition scheme), for all the books in `data/` together. Use the `.wof`
files when possible (about a third smaller). Very large books won't fit even as `.wof` (Lord of the Rings: 1.81 MB,
La bible: 2.42 MB). `debug_books.py` shows every file's size.

#### flashing

1. **Sketch**: open `final_project.ino` in Arduino IDE 2 and click Upload.
2. **Books**: copy the `.txt` / `.wof` files into `app__project/final_project/data/`, close the Serial Monitor, then
   **Ctrl+Shift+P or F1 → "Upload LittleFS to Pico/ESP8266/ESP32"** (restart the IDE once after installing the plugin,
   otherwise the command doesn't appear).

#### to do

- real battery measurement in `getBatteryPercentage()` (mock returning 42 for now)
- remember the reading position after a restart
- for battery optimization : WiFi.mode(WIFI_OFF), btStop(), 80 MHz CPU
