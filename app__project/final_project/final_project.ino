// Word-by-word (RSVP) speed reader
// App from m5stick_project, ported to the ideaspark ESP32 with its built-in
// 0.96" SSD1306 128x64 OLED (I2C, SDA = GPIO 21, SCL = GPIO 22), driven by U8g2.
//
// Books: put .txt files in this sketch's "data" folder and upload them with the
// LittleFS upload tool (Arduino IDE 2: Ctrl+Shift+P -> "Upload LittleFS to
// Pico/ESP8266/ESP32"). Text must be UTF-8; Latin-1 characters (é, à, ç...) are shown.

#include <U8g2lib.h>
#include <Wire.h>
#include <LittleFS.h>
#include <vector>
#include <string>

// --- DISPLAY ---
const int OLED_SDA = 21;
const int OLED_SCL = 22;
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R2 /* 180° = upside down */, /* reset=*/ U8X8_PIN_NONE);
const int SCREEN_W = 128;
const int SCREEN_H = 64;

// Fonts (_tf = full Latin-1 set, needed for French/Spanish accents)
#define FONT_SMALL  u8g2_font_6x10_tf
#define FONT_WORD_L u8g2_font_logisoso16_tf  // Reading word, normal size
#define FONT_WORD_M u8g2_font_helvB10_tf     // Fallback for long words
#define FONT_WORD_S u8g2_font_5x8_tf         // Fallback for very long words
#define FONT_BAR_LABEL u8g2_font_squeezed_r7_tr  // Text on the reading screen's bottom bars

// --- NAVIGATION BUTTONS ---
// Wire each button between the pin and GND (internal pull-ups are enabled).
// GPIO 21 can't be used: it is the OLED's SDA line.
// Note: GPIO 0 is the BOOT button - don't hold it while powering on.
const int PIN_BTN_OK   = 0;  // Menu: apply/click the selection | reading: play/pause
const int PIN_BTN_UP   = 26; // Menu: move up                   | reading: jump 10 words forward
const int PIN_BTN_DOWN = 25; // Menu: move down                 | reading: jump 10 words back
const int PIN_BTN_BACK = 12; // Back to the previous screen (does nothing in the main menu)
const int PIN_BTN_PREV_CHAPTER = 14; // Reading: jump to the start of the previous chapter
const int PIN_BTN_NEXT_CHAPTER = 15; // Reading: jump to the start of the next chapter
const int PIN_BTN_SLOWER = 18;       // Reading: decrease reading speed (-25 wpm)
const int PIN_BTN_FASTER = 19;       // Reading: increase reading speed (+25 wpm)
const int PIN_BTN_DISPLAY = 13;      // Reading: cycle the bottom display (focus / speed / book progress / page words / book words / battery)

const unsigned long DEBOUNCE_MS = 30;

struct Button {
    int pin;
    bool pressed;               // Debounced state
    bool lastRaw;
    unsigned long lastChange;
    bool justPressed;           // Event: pressed during this loop iteration
};

Button buttons[] = {
    {PIN_BTN_OK},
    {PIN_BTN_UP},
    {PIN_BTN_DOWN},
    {PIN_BTN_BACK},
    {PIN_BTN_PREV_CHAPTER},
    {PIN_BTN_NEXT_CHAPTER},
    {PIN_BTN_SLOWER},
    {PIN_BTN_FASTER},
    {PIN_BTN_DISPLAY},
};
enum { BTN_OK, BTN_UP, BTN_DOWN, BTN_BACK, BTN_PREV_CHAPTER, BTN_NEXT_CHAPTER, BTN_SLOWER, BTN_FASTER, BTN_DISPLAY };
const int BUTTON_COUNT = sizeof(buttons) / sizeof(buttons[0]);

// Non-blocking debounce. Each press fires justPressed exactly once.
void updateButtons() {
    unsigned long now = millis();
    for (int i = 0; i < BUTTON_COUNT; i++) {
        Button& b = buttons[i];
        b.justPressed = false;
        if (b.pin < 0) continue;

        bool raw = digitalRead(b.pin) == LOW;
        if (raw != b.lastRaw) {
            b.lastRaw = raw;
            b.lastChange = now;
        }
        if (raw != b.pressed && now - b.lastChange >= DEBOUNCE_MS) {
            b.pressed = raw;
            if (raw) b.justPressed = true;
        }
    }
}

bool pressed(int idx) { return buttons[idx].justPressed; }

// --- THEMES ---
// Monochrome OLED: "Light" simply inverts the whole screen.
const char* themeNames[] = {"Dark", "Light"};
const int THEME_COUNT = 2;
int currentThemeIndex = 0;

// --- LANGUAGES ---
enum Lang { LANG_EN, LANG_FR, LANG_ES };
Lang currentLang = LANG_EN;

enum TextId { T_BOOKS, T_OPTIONS, T_THEME, T_LANG, T_MENU, T_LOADING, TEXT_COUNT };
const char* texts[3][TEXT_COUNT] = {
    {"Books",  "Options",  "Theme",  "Language", "MAIN MENU",      "Loading..."},
    {"Livres", "Options",  "Thème",  "Langue",   "MENU PRINCIPAL", "Chargement..."},
    {"Libros", "Opciones", "Tema",   "Idioma",   "MENÚ PRINCIPAL", "Cargando..."},
};
const char* langCodes[] = {"EN", "FR", "ES"};
const char* txt(int id) { return texts[currentLang][id]; }

// --- APP STATES ---
enum AppState { STATE_MENU, STATE_BOOKS_LIST, STATE_OPTIONS, STATE_READING };
AppState currentState = STATE_MENU;

int menuSelection = 0;
const int menuMaxItems = 2;   // Books, Options
int optionsSelection = 0;   // 0 = theme, 1 = language
bool needRedraw = true;

// --- HARDCODED SAMPLE BOOK ---
std::vector<std::string> sampleWords = {
    "Welcome", "to", "your", "ESP32", "speed", "reader.",
    "This", "custom", "firmware", "implements", "RSVP", "reading,",
    "flashing", "one", "word", "at", "a", "time", "right", "in", "the", "center.",
    "Longer", "words", "stay", "on", "screen", "slightly", "longer.",
    "Punctuation", "marks,", "like", "commas,", "add", "pause", "weight.",
    "Periods.", "double", "the", "delay.",
    "Use", "the", "buttons", "to", "change", "speed,", "pause,", "or", "go", "back."
};

// --- BOOK FILES (LittleFS): .txt and .wof ---
// Books are not loaded into RAM: an index pass stores the byte offset of every
// CHUNK_WORDS-th word, and words are then read from the file one chunk at a time.
//
// .txt: plain UTF-8 text; "<New_Page>" lines mark chapters (see below).
// .wof (Words Optimization Format, made by book_converter/convert_txt_to_wof.py):
//   version 2 (current):
//     wof_version = 2
//     words = – de le un ...      dictionary: words separated by spaces, id = position (0, 1, 2...);
//                                 words are exactly as in the .txt (capitals, punctuation)
//     book = "nr hV | 2f ..."     every word as its base 62 id; "|" = start of a chapter
//   version 1 (older files, still read):
//     dictionary_short_ids = {le:0,de:1,...}   word:id, ids in order; lowercase, no punctuation
//     book = "D6 f2 ..."                       no chapter markers
//   Any other line is ignored.
const int CHUNK_WORDS = 64;
const size_t MAX_WORD_LEN = 48;     // Longer "words" are truncated
const int MAX_BOOKS = 30;

// Set to 1 to print, at boot, the first words of every book on the Serial Monitor
#define SELFTEST_BOOKS 0

bool fsReady = false;
std::vector<std::string> bookFiles; // Full paths of the .txt / .wof files found
int bookSelection = 0;              // Selected entry in the Books list
int openedBookIdx = -2;             // Entry currently loaded (-2 = none)
std::string listMessage = "";       // Error/status line on the Books screen

bool readingFromFile = false;       // false = built-in sample book
File bookFile;
std::vector<uint32_t> chunkOffsets; // Byte offset of the first word of each chunk
int fileWordCount = 0;
std::vector<std::string> chunkWords;
int loadedChunk = -1;

// .wof only. The dictionary stays in the file: dictBlockOffsets holds the byte
// offset of every DICT_BLOCK-th entry (~6 KB for a 23 000-word dictionary,
// instead of ~93 KB for one offset per word, which may not fit in one block of RAM).
bool bookIsWof = false;
int wofVersion = 0;                     // 1 = "dictionary_short_ids = {...}", 2 = "words = ..."
File dictFile;                          // Second handle on the .wof, for dictionary lookups
const int DICT_BLOCK = 16;
std::vector<uint32_t> dictBlockOffsets;
int dictWordCount = 0;

// Chapters: book_converter writes "<New_Page>" on its own line at the start of
// each chapter. The marker is never shown; chapterStarts holds the index of the
// first word of every chapter (always starts with 0).
const char* CHAPTER_MARKER = "<New_Page>";
const size_t CHAPTER_MARKER_LEN = 10;
std::vector<int> chapterStarts = {0};

static inline bool isSeparator(char c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\v';
}

// Case-insensitive check of a 4-character extension such as ".txt"
static bool hasExtension(const std::string& s, const char* ext) {
    if (s.size() < 4) return false;
    std::string e = s.substr(s.size() - 4);
    for (auto& ch : e) ch = tolower(ch);
    return e == ext;
}
static bool isWofPath(const std::string& s) { return hasExtension(s, ".wof"); }
static bool isBookPath(const std::string& s) { return hasExtension(s, ".txt") || isWofPath(s); }

// Base 62 digit value (0-9, a-z = 10-35, A-Z = 36-61), -1 if not a digit
static int base62Value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 36;
    return -1;
}

// Find every .txt / .wof file in the root of the filesystem
void scanBooks() {
    bookFiles.clear();
    if (!fsReady) return;
    File root = LittleFS.open("/");
    if (!root || !root.isDirectory()) return;
    File f = root.openNextFile();
    while (f && (int)bookFiles.size() < MAX_BOOKS) {
        if (!f.isDirectory()) {
            std::string path = f.path();
            if (isBookPath(path)) bookFiles.push_back(path);
        }
        f = root.openNextFile();
    }
}

bool openTxtBook();
bool openWofBook();

// Opens a .txt or .wof file and builds the chunk index. Returns false if the
// file can't be opened or contains no words.
bool openBook(const std::string& path) {
    if (bookFile) bookFile.close();
    if (dictFile) dictFile.close();
    chunkOffsets.clear();
    chunkWords.clear();
    dictBlockOffsets.clear();
    dictBlockOffsets.shrink_to_fit();
    dictWordCount = 0;
    fileWordCount = 0;
    loadedChunk = -1;
    chapterStarts.clear();
    chapterStarts.push_back(0);

    bookIsWof = isWofPath(path);
    bookFile = LittleFS.open(path.c_str(), "r");
    if (!bookFile) return false;

    bool ok = bookIsWof ? openWofBook() : openTxtBook();
    Serial.printf("Opened %s: %d words, %d chapters", path.c_str(), fileWordCount, (int)chapterStarts.size());
    if (bookIsWof) Serial.printf(", %d dictionary words", dictWordCount);
    Serial.println();

    if (!ok || fileWordCount == 0) {
        bookFile.close();
        if (dictFile) dictFile.close();
        return false;
    }
    return true;
}

// .wof index pass: one read through the file.
// - dictionary line: record the offset of every DICT_BLOCK-th entry
// - book line: record the offset of every CHUNK_WORDS-th id, and where chapters start
bool openWofBook() {
    const std::string DICT_PREFIX  = "dictionary_short_ids = {";   // Version 1
    const std::string WORDS_PREFIX = "words = ";                   // Version 2
    const std::string BOOK_PREFIX  = "book = \"";
    enum { LINE_START, SKIP_LINE, DICT_WORD, DICT_ID, WORDS_LIST, BOOK_IDS } state = LINE_START;
    wofVersion = 0;

    std::string prefix;        // Start of the current line, to recognise it
    uint32_t entryStart = 0;   // Offset of the current dictionary entry
    int entryId = 0;           // Id parsed from the current dictionary entry
    bool idsInOrder = true;
    bool inEntry = false;      // Inside a word on the "words = " line
    bool inId = false;         // Inside an id on the book line

    uint8_t buf[512];
    uint32_t pos = 0;
    int n;
    while ((n = bookFile.read(buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++, pos++) {
            char c = (char)buf[i];
            switch (state) {
                case LINE_START:
                    if (c == '\n') { prefix.clear(); break; }
                    prefix += c;
                    if (prefix == DICT_PREFIX) {
                        wofVersion = 1;
                        state = DICT_WORD;
                        entryStart = pos + 1;
                    } else if (prefix == WORDS_PREFIX) {
                        wofVersion = 2;
                        state = WORDS_LIST;
                        inEntry = false;
                    } else if (prefix == BOOK_PREFIX) {
                        state = BOOK_IDS;
                        inId = false;
                    } else if (DICT_PREFIX.compare(0, prefix.size(), prefix) != 0 &&
                               WORDS_PREFIX.compare(0, prefix.size(), prefix) != 0 &&
                               BOOK_PREFIX.compare(0, prefix.size(), prefix) != 0) {
                        state = SKIP_LINE;     // Some other line: ignore it
                    }
                    break;

                case SKIP_LINE:
                    if (c == '\n') { state = LINE_START; prefix.clear(); }
                    break;

                case DICT_WORD:            // Word part of "word:id"
                    if (c == ':') { state = DICT_ID; entryId = 0; }
                    else if (c == '}' || c == '\n') state = SKIP_LINE;   // Empty dictionary
                    break;

                case DICT_ID:              // Id part of "word:id"
                    if (c == ',' || c == '}' || c == '\n') {
                        // Entries are in id order, so entry k has id k
                        if (entryId != dictWordCount) idsInOrder = false;
                        if (dictWordCount % DICT_BLOCK == 0) dictBlockOffsets.push_back(entryStart);
                        dictWordCount++;
                        if (c == ',') { state = DICT_WORD; entryStart = pos + 1; }
                        else state = (c == '\n') ? LINE_START : SKIP_LINE;
                        if (c == '\n') prefix.clear();
                    } else {
                        int v = base62Value(c);
                        if (v >= 0) entryId = entryId * 62 + v;
                    }
                    break;

                case WORDS_LIST:           // Version 2: "word word word ..." until the end of the line
                    if (c == '\n') {
                        state = LINE_START;
                        prefix.clear();
                    } else if (c == ' ') {
                        inEntry = false;
                    } else if (!inEntry) {
                        if (dictWordCount % DICT_BLOCK == 0) dictBlockOffsets.push_back(pos);
                        dictWordCount++;
                        inEntry = true;
                    }
                    break;

                case BOOK_IDS:             // "id id | id ..." until the closing quote
                    if (c == '"' || c == '\n') {
                        state = (c == '\n') ? LINE_START : SKIP_LINE;
                        if (c == '\n') prefix.clear();
                    } else if (c == ' ') {
                        inId = false;
                    } else if (c == '|') {  // Version 2: a chapter starts at the next word
                        inId = false;
                        if (chapterStarts.back() != fileWordCount) chapterStarts.push_back(fileWordCount);
                    } else if (!inId) {
                        if (fileWordCount % CHUNK_WORDS == 0) chunkOffsets.push_back(pos);
                        fileWordCount++;
                        inId = true;
                    }
                    break;
            }
        }
    }

    // A marker after the last word doesn't start a real chapter
    if (chapterStarts.size() > 1 && chapterStarts.back() >= fileWordCount) chapterStarts.pop_back();

    Serial.printf("WOF version %d\n", wofVersion);
    if (!idsInOrder) Serial.println("WOF warning: dictionary ids are not in order 0,1,2...");
    if (dictWordCount == 0) return false;
    dictFile = LittleFS.open(bookFile.path(), "r");
    return (bool)dictFile;
}

// .wof: the word with this id, read from the dictionary in the file
std::string wofWord(int id) {
    if (id < 0 || id >= dictWordCount || !dictFile) return "?";
    dictFile.seek(dictBlockOffsets[id / DICT_BLOCK]);
    int skip = id % DICT_BLOCK;         // Entries to skip inside the block

    // Version 1: "word:id,word:id"   Version 2: "word word word"
    const char entrySep = (wofVersion == 2) ? ' ' : ',';

    std::string w;
    uint8_t buf[128];
    int n;
    while ((n = dictFile.read(buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++) {
            char c = (char)buf[i];
            if (skip > 0) {
                if (c == entrySep) skip--;
                continue;
            }
            if (c == entrySep || c == '\n' || c == '\r') return w;
            if (wofVersion != 2 && (c == ':' || c == '}')) return w;
            if (w.size() < MAX_WORD_LEN) w += c;
        }
    }
    return w;
}

// .wof: reads chunk `c` (CHUNK_WORDS ids) and turns the ids into words
void loadWofChunk(int c) {
    bookFile.seek(chunkOffsets[c]);
    std::vector<int> ids;
    ids.reserve(CHUNK_WORDS);

    int id = 0;
    bool inId = false;
    bool done = false;
    uint8_t buf[256];
    int n;
    while (!done && (int)ids.size() < CHUNK_WORDS && (n = bookFile.read(buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n && (int)ids.size() < CHUNK_WORDS; i++) {
            char ch = (char)buf[i];
            int v = base62Value(ch);
            if (v >= 0) {
                id = inId ? id * 62 + v : v;
                inId = true;
            } else {
                if (inId) ids.push_back(id);
                inId = false;
                if (ch == '"' || ch == '\n') { done = true; break; }
            }
        }
    }
    if (inId && (int)ids.size() < CHUNK_WORDS) ids.push_back(id);

    for (int wid : ids) chunkWords.push_back(wofWord(wid));
}

// .txt index pass: chapter markers are recorded and skipped, words are counted
bool openTxtBook() {

    // Called at the end of each word: chapter markers are recorded and skipped,
    // real words are counted (and every CHUNK_WORDS-th one indexed)
    std::string word;          // Only the first few bytes are kept (enough to spot the marker)
    uint32_t wordStart = 0;
    auto endWord = [&]() {
        if (word == CHAPTER_MARKER) {
            if (chapterStarts.back() != fileWordCount) chapterStarts.push_back(fileWordCount);
        } else {
            if (fileWordCount % CHUNK_WORDS == 0) chunkOffsets.push_back(wordStart);
            fileWordCount++;
        }
        word.clear();
    };

    uint8_t buf[512];
    uint32_t pos = 0;
    bool inWord = false;
    int n;
    while ((n = bookFile.read(buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++, pos++) {
            if (isSeparator(buf[i])) {
                if (inWord) endWord();
                inWord = false;
            } else {
                if (!inWord) { wordStart = pos; inWord = true; }
                if (word.size() <= CHAPTER_MARKER_LEN) word += (char)buf[i];
            }
        }
    }
    if (inWord) endWord();

    // A marker after the last word doesn't start a real chapter
    if (chapterStarts.size() > 1 && chapterStarts.back() >= fileWordCount) chapterStarts.pop_back();
    return true;
}

// Reads the words of chunk `c` from the open file into chunkWords
void loadChunk(int c) {
    chunkWords.clear();
    loadedChunk = c;
    if (c < 0 || c >= (int)chunkOffsets.size()) return;
    if (bookIsWof) { loadWofChunk(c); return; }
    bookFile.seek(chunkOffsets[c]);

    std::string w;
    uint8_t buf[256];
    int n;
    while ((int)chunkWords.size() < CHUNK_WORDS && (n = bookFile.read(buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n && (int)chunkWords.size() < CHUNK_WORDS; i++) {
            char ch = (char)buf[i];
            if (isSeparator(ch)) {
                if (!w.empty() && w != CHAPTER_MARKER) chunkWords.push_back(w);
                w.clear();
            } else if (w.size() < MAX_WORD_LEN) {
                w += ch;
            }
        }
    }
    if (!w.empty() && w != CHAPTER_MARKER && (int)chunkWords.size() < CHUNK_WORDS) chunkWords.push_back(w);

    // Strip a UTF-8 byte order mark from the very first word
    if (c == 0 && !chunkWords.empty() && chunkWords[0].compare(0, 3, "\xEF\xBB\xBF") == 0) {
        chunkWords[0].erase(0, 3);
    }
}

int wordCount() {
    return readingFromFile ? fileWordCount : (int)sampleWords.size();
}

std::string getWord(int i) {
    if (!readingFromFile) {
        return (i >= 0 && i < (int)sampleWords.size()) ? sampleWords[i] : "";
    }
    if (i < 0 || i >= fileWordCount) return "";
    int c = i / CHUNK_WORDS;
    if (c != loadedChunk) loadChunk(c);
    int idx = i % CHUNK_WORDS;
    return idx < (int)chunkWords.size() ? chunkWords[idx] : "";
}

// True if the string is valid UTF-8
static bool isValidUTF8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        uint8_t c = s[i];
        int extra = (c < 0x80) ? 0 : ((c & 0xE0) == 0xC0) ? 1 : ((c & 0xF0) == 0xE0) ? 2 : ((c & 0xF8) == 0xF0) ? 3 : -1;
        if (extra < 0 || i + extra >= s.size()) return false;   // Bad lead byte / cut short
        for (int k = 1; k <= extra; k++) {
            if (((uint8_t)s[i + k] & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}

// Converts a Latin-1 string (e.g. a file name written by a Windows tool,
// where "é" is the single byte 0xE9) to UTF-8 so the display can draw it
static std::string latin1ToUTF8(const std::string& s) {
    std::string out;
    for (uint8_t c : s) {
        if (c < 0x80) out += (char)c;
        else { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
    }
    return out;
}

// Display name: "/my_book.txt" -> "my_book", "/my_book.wof" -> "my_book (wof)"
std::string bookTitle(const std::string& path) {
    std::string name = path;
    size_t slash = name.find_last_of('/');
    if (slash != std::string::npos) name = name.substr(slash + 1);
    bool wof = isWofPath(name);
    if (isBookPath(name)) name = name.substr(0, name.size() - 4);
    if (!isValidUTF8(name)) name = latin1ToUTF8(name);
    if (wof) name += " (wof)";
    return name;
}

// --- READING ENGINE ---
int currentWordIndex = 0;
bool isPlaying = false;
// Reading speed in words per minute, changed with the SLOWER/FASTER buttons
const int MIN_WPM = 100;
const int MAX_WPM = 500;
const int WPM_STEP = 25;
int readingWPM = 300;
unsigned long lastWordTime = 0;

// Bottom (yellow) part of the reading screen, cycled with PIN_BTN_DISPLAY
const int DISPLAY_FOCUS    = 0;  // Nothing
const int DISPLAY_SPEED    = 1;  // Speed bar: MIN_WPM = empty, MAX_WPM = full
const int DISPLAY_PROGRESS = 2;  // Book progress bar: current page / number of pages
const int DISPLAY_PAGE_WORDS = 3; // Page progress bar: current word in the page / words in the page
const int DISPLAY_BOOK_WORDS = 4; // Book progress bar: current word in the book / words in the book
const int DISPLAY_BATTERY    = 5; // Battery level bar
const int DISPLAY_MODE_COUNT = 6;

// Battery level in percent (0-100).
// TODO: mock value for now, replace with a real measurement.
int getBatteryPercentage() {
    return 42;
}
int displayMode = DISPLAY_FOCUS;

// Index of the chapter ("page") the current word belongs to
int currentChapter() {
    int c = 0;
    while (c + 1 < (int)chapterStarts.size() && chapterStarts[c + 1] <= currentWordIndex) c++;
    return c;
}

// --- FUNCTION PROTOTYPES ---
void drawMenu();
void drawBooksList();
void drawOptions();
void drawReading();
void handleInput();
void openSelectedBook();
void advanceReading();
unsigned long calculateWordDelay(const std::string& word);

void setup() {
    Serial.begin(115200);

    for (int i = 0; i < BUTTON_COUNT; i++) {
        if (buttons[i].pin >= 0) pinMode(buttons[i].pin, INPUT_PULLUP);
    }

    Wire.begin(OLED_SDA, OLED_SCL);
    oled.setBusClock(400000);
    oled.begin();

    // Internal flash filesystem holding the .txt books (formatted on first use)
    fsReady = LittleFS.begin(true);
    scanBooks();
    Serial.printf("LittleFS %s, %d book(s)\n", fsReady ? "ok" : "FAILED", (int)bookFiles.size());

#if SELFTEST_BOOKS
    // Open every book and print a few words from the start and from the middle
    for (auto& path : bookFiles) {
        unsigned long t0 = millis();
        bool ok = openBook(path);
        readingFromFile = ok;
        Serial.printf("  indexed in %lu ms, free heap %u\n", millis() - t0, (unsigned)ESP.getFreeHeap());
        if (!ok) continue;
        int starts[] = {0, fileWordCount / 2};
        for (int s : starts) {
            unsigned long t1 = millis();
            Serial.printf("  @%d:", s);
            for (int i = s; i < min(fileWordCount, s + 15); i++) Serial.printf(" %s", getWord(i).c_str());
            Serial.printf("   (%lu ms)\n", millis() - t1);
        }
    }
    readingFromFile = false;
    openedBookIdx = -2;
    if (bookFile) bookFile.close();
    if (dictFile) dictFile.close();
#endif

    currentWordIndex = 0;
    isPlaying = false;
}

void loop() {
    updateButtons();
    handleInput();
    if (currentState == STATE_READING) advanceReading();

    // Only push a new frame over I2C when something changed
    if (needRedraw) {
        needRedraw = false;
        oled.clearBuffer();
        oled.setDrawColor(1);
        oled.setFontMode(1);
        switch (currentState) {
            case STATE_MENU:       drawMenu();      break;
            case STATE_BOOKS_LIST: drawBooksList(); break;
            case STATE_OPTIONS:    drawOptions();   break;
            case STATE_READING:    drawReading();   break;
        }
        if (currentThemeIndex == 1) {   // Light theme: invert everything
            oled.setDrawColor(2);
            oled.drawBox(0, 0, SCREEN_W, SCREEN_H);
            oled.setDrawColor(1);
        }
        oled.sendBuffer();
    }

    delay(5);
}

// --- INPUT HANDLING ---
// OK (0)    : menu: apply/click the selection | reading: play/pause
// UP (26)   : menu: move up                   | reading: jump 10 words forward
// DOWN (25) : menu: move down                 | reading: jump 10 words back
// BACK (12) : previous screen (Books/Options -> main menu, reading -> Books list);
//             does nothing in the main menu
// PREV CHAPTER (14) / NEXT CHAPTER (15) : reading only, jump to a chapter start
// SLOWER (18) / FASTER (19) : reading only, speed -/+ 25 wpm (100 to 500 wpm)
// DISPLAY (13) : reading only, bottom display: focus -> speed -> book progress -> page words -> book words -> battery

// Moves a list selection with UP/DOWN (wraps around). Returns true if it moved.
bool moveSelection(int& sel, int count) {
    if (count <= 0) return false;
    if (pressed(BTN_UP))   { sel = (sel - 1 + count) % count; return true; }
    if (pressed(BTN_DOWN)) { sel = (sel + 1) % count;         return true; }
    return false;
}

void handleInput() {
    bool changed = false;

    switch (currentState) {
        case STATE_MENU:
            if (moveSelection(menuSelection, menuMaxItems)) changed = true;
            if (pressed(BTN_OK)) {
                if (menuSelection == 0) {
                    scanBooks();
                    if (bookSelection > (int)bookFiles.size()) bookSelection = 0;
                    listMessage = "";
                    currentState = STATE_BOOKS_LIST;
                } else {
                    optionsSelection = 0;
                    currentState = STATE_OPTIONS;
                }
                changed = true;
            }
            break;

        case STATE_BOOKS_LIST: {
            // Entries: the .txt books, then the built-in sample
            int entries = (int)bookFiles.size() + 1;
            if (moveSelection(bookSelection, entries)) {
                listMessage = "";
                changed = true;
            }
            if (pressed(BTN_OK)) {
                openSelectedBook();
                changed = true;
            }
            break;
        }

        case STATE_OPTIONS:
            // Entries: Theme, Language
            if (moveSelection(optionsSelection, 2)) changed = true;
            if (pressed(BTN_OK)) {
                if (optionsSelection == 0) currentThemeIndex = (currentThemeIndex + 1) % THEME_COUNT;
                else                       currentLang = (Lang)((currentLang + 1) % 3);
                changed = true;
            }
            break;

        case STATE_READING:
            if (pressed(BTN_OK)) {
                isPlaying = !isPlaying;
                lastWordTime = millis();
                changed = true;
            }
            if (pressed(BTN_PREV_CHAPTER) || pressed(BTN_NEXT_CHAPTER)) {
                // Chapter the current word belongs to
                int c = currentChapter();
                if (pressed(BTN_NEXT_CHAPTER)) {
                    if (c + 1 < (int)chapterStarts.size()) currentWordIndex = chapterStarts[c + 1];
                } else {
                    currentWordIndex = chapterStarts[max(0, c - 1)];
                }
                lastWordTime = millis();
                changed = true;
            }
            if (pressed(BTN_UP)) {          // Jump 10 words forward
                currentWordIndex = min(wordCount() - 1, currentWordIndex + 10);
                lastWordTime = millis();
                changed = true;
            }
            if (pressed(BTN_DOWN)) {        // Jump 10 words back
                currentWordIndex = max(0, currentWordIndex - 10);
                lastWordTime = millis();
                changed = true;
            }
            if (pressed(BTN_DISPLAY)) {
                displayMode = (displayMode + 1) % DISPLAY_MODE_COUNT;
                changed = true;
            }
            if (pressed(BTN_SLOWER) && readingWPM > MIN_WPM) {
                readingWPM = max(MIN_WPM, readingWPM - WPM_STEP);
                changed = true;
            }
            if (pressed(BTN_FASTER) && readingWPM < MAX_WPM) {
                readingWPM = min(MAX_WPM, readingWPM + WPM_STEP);
                changed = true;
            }
            break;
    }

    // Back to the previous screen (the reading position is kept)
    if (pressed(BTN_BACK) && currentState != STATE_MENU) {
        if (currentState == STATE_READING) {
            isPlaying = false;
            currentState = STATE_BOOKS_LIST;
        } else {
            currentState = STATE_MENU;
        }
        changed = true;
    }

    if (changed) needRedraw = true;
}

// Opens the book selected in the Books list and starts reading.
// Re-opening the book you were already reading resumes where you left off.
void openSelectedBook() {
    bool isSample = bookSelection >= (int)bookFiles.size();

    if (bookSelection != openedBookIdx) {
        if (isSample) {
            if (bookFile) bookFile.close();
            readingFromFile = false;
            chapterStarts = {0};    // The sample is a single chapter
        } else {
            // Indexing a large file takes a moment, so say so
            oled.clearBuffer();
            oled.setFont(FONT_SMALL);
            oled.drawUTF8((SCREEN_W - oled.getUTF8Width(txt(T_LOADING))) / 2, 36, txt(T_LOADING));
            if (currentThemeIndex == 1) {
                oled.setDrawColor(2);
                oled.drawBox(0, 0, SCREEN_W, SCREEN_H);
                oled.setDrawColor(1);
            }
            oled.sendBuffer();

            if (!openBook(bookFiles[bookSelection])) {
                readingFromFile = false;
                openedBookIdx = -2;
                listMessage = "Can't read file/empty";
                return;
            }
            readingFromFile = true;
        }
        openedBookIdx = bookSelection;
        currentWordIndex = 0;
    }

    listMessage = "";
    currentState = STATE_READING;
    isPlaying = true;
    lastWordTime = millis();
}

void advanceReading() {
    int total = wordCount();
    if (total == 0) return;
    if (currentWordIndex >= total) currentWordIndex = total - 1;

    if (isPlaying && millis() - lastWordTime > calculateWordDelay(getWord(currentWordIndex))) {
        currentWordIndex++;
        if (currentWordIndex >= total) {
            currentWordIndex = 0;
            isPlaying = false; // Stop at end of book
        }
        lastWordTime = millis();
        needRedraw = true;
    }
}

unsigned long calculateWordDelay(const std::string& word) {
    float baseDelay = (60.0f / readingWPM) * 1000.0f; // ms per word

    // Length factor: longer words stay slightly longer
    float lengthFactor = 1.0f + (max(0, (int)word.length() - 5) * 0.05f);

    // Punctuation multipliers
    float punctFactor = 1.0f;
    if (!word.empty()) {
        char lastChar = word.back();
        if (lastChar == '.' || lastChar == '!' || lastChar == '?') punctFactor = 2.0f;
        else if (lastChar == ',' || lastChar == ';' || lastChar == ':') punctFactor = 1.5f;
    }

    return (unsigned long)(baseDelay * lengthFactor * punctFactor);
}

// --- DRAWING HELPERS ---

// Cuts a UTF-8 string so it fits in maxW pixels with the current font,
// adding "~" when shortened. Never splits a multi-byte character.
std::string fitUTF8(const std::string& s, int maxW) {
    if (oled.getUTF8Width(s.c_str()) <= maxW) return s;
    std::string out = s;
    while (!out.empty()) {
        // Drop the last whole UTF-8 character
        size_t cut = out.size() - 1;
        while (cut > 0 && ((uint8_t)out[cut] & 0xC0) == 0x80) cut--;
        out.erase(cut);
        std::string candidate = out + "~";
        if (oled.getUTF8Width(candidate.c_str()) <= maxW) return candidate;
    }
    return "~";
}

// Draws a menu line; the selected one is shown as a filled bar with inverted text
void drawItem(int y, const char* text, bool selected) {
    const int h = 11;
    if (selected) {
        oled.drawBox(0, y - h + 2, SCREEN_W, h);
        oled.setDrawColor(0);
    }
    std::string t = fitUTF8(text, SCREEN_W - 6);
    oled.drawUTF8(3, y, t.c_str());
    oled.setDrawColor(1);
}

// --- RENDER SCREENS ---
// The OLED is two-colour: a 16 px yellow band and a 48 px blue area. With the
// screen rotated 180°, the yellow band is at the bottom (y = 48..63).
// Menu screens: choices in the blue area, page title in the yellow band.
const int YELLOW_TOP = SCREEN_H - 16;

// Yellow band: a line, then the page title, centred
void drawPageTitle(const char* title) {
    oled.setFont(FONT_SMALL);
    oled.drawHLine(0, YELLOW_TOP + 1, SCREEN_W);
    std::string t = fitUTF8(title, SCREEN_W);
    oled.drawUTF8((SCREEN_W - oled.getUTF8Width(t.c_str())) / 2, SCREEN_H - 3, t.c_str());
}

void drawMenu() {
    oled.setFont(FONT_SMALL);
    const char* items[] = {txt(T_BOOKS), txt(T_OPTIONS)};
    for (int i = 0; i < menuMaxItems; i++) {
        drawItem(13 + i * 15, items[i], i == menuSelection);
    }
    drawPageTitle(txt(T_MENU));
}

void drawBooksList() {
    int total = (int)bookFiles.size() + 1;  // + built-in sample

    // Blue area: scrolling window of up to 4 entries around the selection
    oled.setFont(FONT_SMALL);
    const int visible = 4;
    int first = max(0, min(bookSelection - visible + 1, total - visible));
    first = max(0, min(first, bookSelection));
    for (int i = first; i < min(total, first + visible); i++) {
        std::string name = (i < (int)bookFiles.size()) ? bookTitle(bookFiles[i]) : "Sample (built-in)";
        drawItem(10 + (i - first) * 12, name.c_str(), i == bookSelection);
    }

    // Yellow band: page title, or an error/status message instead when there is one
    const char* msg = !fsReady ? "Storage not available" : listMessage.c_str();
    if (msg[0]) {
        drawPageTitle(msg);
    } else {
        char title[32];
        snprintf(title, sizeof(title), "%s (%d)", txt(T_BOOKS), total);
        drawPageTitle(title);
    }
}

void drawOptions() {
    oled.setFont(FONT_SMALL);
    char line[40];
    snprintf(line, sizeof(line), "%s: %s", txt(T_THEME), themeNames[currentThemeIndex]);
    drawItem(13, line, optionsSelection == 0);
    snprintf(line, sizeof(line), "%s: %s", txt(T_LANG), langCodes[currentLang]);
    drawItem(28, line, optionsSelection == 1);

    drawPageTitle(txt(T_OPTIONS));
}

// Progress bar filling the yellow band, with a centred label drawn in XOR:
// its pixels take the opposite colour of whatever is under them (filled or empty)
void drawBarWithLabel(float fraction, const char* label) {
    const int barY = YELLOW_TOP + 2;            // Leaves 1 px below the blue area
    const int barH = SCREEN_H - barY;
    fraction = constrain(fraction, 0.0f, 1.0f);

    oled.setDrawColor(1);
    oled.drawFrame(0, barY, SCREEN_W, barH);
    oled.drawBox(0, barY, (int)(fraction * SCREEN_W + 0.5f), barH);

    // One fixed font for every label, left-aligned. squeezed_r7 is 7 px tall but
    // narrow: the longest label ("Book words : 888 888 / 888 888") is 104 px wide.
    // ASCII only (_tr), which is all the labels use.
    oled.setFont(FONT_BAR_LABEL);
    oled.setFontMode(1);                        // Transparent background
    oled.setDrawColor(2);                       // XOR = negative of the bar
    int capH = oled.getAscent();
    oled.drawStr(3, barY + (barH + capH) / 2, label);  // Left, vertically centred
    oled.setDrawColor(1);
}

// "12745" -> "12 745" (space as thousands separator)
void formatThousands(int n, char* out, size_t size) {
    char digits[16];
    snprintf(digits, sizeof(digits), "%d", n);
    int len = strlen(digits);
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < size; i++) {
        if (i > 0 && (len - i) % 3 == 0 && o + 2 < size) out[o++] = ' ';
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

void drawReading() {
    int total = wordCount();
    if (total == 0) return;

    // Bottom (yellow) part, depending on the display mode
    char label[48];
    if (displayMode == DISPLAY_PAGE_WORDS) {
        int c = currentChapter();
        int start = chapterStarts[c];
        int end = (c + 1 < (int)chapterStarts.size()) ? chapterStarts[c + 1] : total;
        int wordInPage = currentWordIndex - start + 1;
        int pageWords = max(1, end - start);
        char a[16], b[16];
        formatThousands(wordInPage, a, sizeof(a));
        formatThousands(pageWords, b, sizeof(b));
        snprintf(label, sizeof(label), "Page words : %s / %s", a, b);
        drawBarWithLabel((float)wordInPage / pageWords, label);
    } else if (displayMode == DISPLAY_BOOK_WORDS) {
        int wordInBook = currentWordIndex + 1;
        char a[16], b[16];
        formatThousands(wordInBook, a, sizeof(a));
        formatThousands(total, b, sizeof(b));
        snprintf(label, sizeof(label), "Book words : %s / %s", a, b);
        drawBarWithLabel((float)wordInBook / total, label);
    } else if (displayMode == DISPLAY_BATTERY) {
        int pct = constrain(getBatteryPercentage(), 0, 100);
        snprintf(label, sizeof(label), "Battery : %d%%", pct);
        drawBarWithLabel(pct / 100.0f, label);
    } else if (displayMode == DISPLAY_SPEED) {
        int wpm = readingWPM;
        snprintf(label, sizeof(label), "WPM : %dwpm", wpm);
        drawBarWithLabel((float)(wpm - MIN_WPM) / (MAX_WPM - MIN_WPM), label);
    } else if (displayMode == DISPLAY_PROGRESS) {
        int pages = (int)chapterStarts.size();
        int page = currentChapter() + 1;
        snprintf(label, sizeof(label), "Page : %d/%d", page, pages);
        drawBarWithLabel((float)page / pages, label);
    }

    // Current word, centred in the blue area. Falls back to smaller fonts for long words.
    std::string word = getWord(currentWordIndex);
    const uint8_t* fonts[] = {FONT_WORD_L, FONT_WORD_M, FONT_WORD_S};
    int baselines[] = {40, 37, 36};
    for (int f = 0; f < 3; f++) {
        oled.setFont(fonts[f]);
        int w = oled.getUTF8Width(word.c_str());
        if (w <= SCREEN_W || f == 2) {
            std::string shown = (w <= SCREEN_W) ? word : fitUTF8(word, SCREEN_W);
            int x = max(0, (SCREEN_W - oled.getUTF8Width(shown.c_str())) / 2);
            oled.drawUTF8(x, baselines[f], shown.c_str());
            break;
        }
    }
}
