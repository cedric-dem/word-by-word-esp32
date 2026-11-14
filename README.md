# word-by-word-esp32

The goal is a word-by-word reader (RSVP: Rapid Serial Visual Presentation) running on an ESP32. Books are shown one
word at a time in the middle of a small screen, at an adjustable speed.

Current hardware: **ideaspark ESP32** with its built-in **0.96" SSD1306 OLED** (128x64, I2C).

```
word-by-word-esp32/
├── app__project/final_project/   Arduino sketch to flash on the ESP32
│   ├── final_project.ino
│   └── data/                     books (.txt) uploaded to the ESP32's flash (LittleFS)
└── book_converter/               Python scripts: epub -> txt -> wof
    ├── books_epub/
    ├── books_txt/
    └── books_wof/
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

> The ESP32 sketch does not read `.wof` files yet; only `.txt` books are listed.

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
| 18 | — | slower (−10%) |
| 19 | — | faster (+10%) |

Notes on pins:

- **GPIO 0** is also the BOOT button: don't hold it while powering on, or the board starts in upload mode.
- **GPIO 12** sets the flash voltage at power-on: a button to GND is fine, never pull it up to 3.3V.
- **GPIO 34, 35, 36, 39** are input-only with no internal pull-up: they float and can't be used for buttons without
  an external 10k resistor to 3.3V.
- GPIO 6–11 (internal flash) and 1/3 (USB serial) are not usable.

Not assigned to a button yet: *hide / switch layout* (the code has a `focusMode` that hides the top line and the
progress bar).

### software

C++ code (Arduino), one sketch: `final_project.ino`.

#### screens

- **Main menu**: Books, Options, Language
- **Books**: every `.txt` file found in the flash, plus a built-in sample book
- **Options**: theme (Dark / Light = inverted screen), language (EN / FR / ES)
- **Reading**: the current word in the middle (smaller font for long words), with
  - top left: progress in the book (%)
  - top centre: "paused" when paused
  - top right: speed in words per minute
  - bottom: progress bar

#### reading speed

- Base speed 300 wpm, adjustable from 150 to 450 wpm in 10% steps (reset to 300 at power-on).
- Longer words stay on screen a bit longer (+5% per letter after the 5th).
- A word ending with `,` `;` `:` stays 1.5× longer, one ending with `.` `!` `?` stays 2× longer.

#### books on the ESP32

Books are `.txt` files (UTF-8, accents like é à ç are shown) stored in the ESP32's flash with LittleFS. They are never
loaded fully in RAM: when a book is opened, the code indexes it (position of every 64th word and of every chapter),
then reads the words from the file 64 at a time.

Reopening the book you were reading resumes where you left off (until the board restarts).

Space for books: **1.4 MB** (default partition scheme). Very large books (the Bible, Lord of the Rings…) won't fit.

#### flashing

1. **Sketch**: open `final_project.ino` in Arduino IDE 2 and click Upload.
2. **Books**: copy the `.txt` files into `app__project/final_project/data/`, close the Serial Monitor, then
   **Ctrl+Shift+P → "Upload LittleFS to Pico/ESP8266/ESP32"** (restart the IDE once after installing the plugin,
   otherwise the command doesn't appear).

Uploading the sketch does not erase the books; re-upload the books only when the `data` folder changes.

Books can also be uploaded from a terminal, in the `final_project` folder (port COM9 here):

```bash
"C:\Users\demue\AppData\Local\Arduino15\packages\esp32\tools\mklittlefs\4.0.2-db0513a\mklittlefs.exe" -c data -b 4096 -p 256 -s 0x160000 littlefs.bin
```

```bash
"C:\Users\demue\AppData\Local\Arduino15\packages\esp32\tools\esptool_py\5.3.1\esptool.exe" --chip esp32 --port COM9 --baud 921600 write-flash 0x290000 littlefs.bin
```

#### debugging

Serial Monitor at **115200** baud:

- at boot: `LittleFS ok, N book(s)` (0 books = the books were not uploaded)
- when a book is opened: `Opened /<name>.txt: N words, N chapters`

#### to do

- read the optimized `.wof` format, not only `.txt`
- a button for *hide / switch layout*
- remember the reading position after a restart
