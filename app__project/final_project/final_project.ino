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
const int PIN_BTN_SLOWER = 18;       // Reading: decrease reading speed (-10%)
const int PIN_BTN_FASTER = 19;       // Reading: increase reading speed (+10%)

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
};
enum { BTN_OK, BTN_UP, BTN_DOWN, BTN_BACK, BTN_PREV_CHAPTER, BTN_NEXT_CHAPTER, BTN_SLOWER, BTN_FASTER };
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

enum TextId { T_BOOKS, T_OPTIONS, T_THEME, T_LANG, T_MENU, T_LOADING, T_PAUSED, TEXT_COUNT };
const char* texts[3][TEXT_COUNT] = {
    {"Books",  "Options",  "Theme",  "Language", "MAIN MENU",      "Loading...",    "paused"},
    {"Livres", "Options",  "Thème",  "Langue",   "MENU PRINCIPAL", "Chargement...", "pause"},
    {"Libros", "Opciones", "Tema",   "Idioma",   "MENÚ PRINCIPAL", "Cargando...",   "pausa"},
};
const char* langCodes[] = {"EN", "FR", "ES"};
const char* txt(int id) { return texts[currentLang][id]; }

// --- APP STATES ---
enum AppState { STATE_MENU, STATE_BOOKS_LIST, STATE_OPTIONS, STATE_READING };
AppState currentState = STATE_MENU;

int menuSelection = 0;
const int menuMaxItems = 3;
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

// --- TEXT FILE BOOKS (LittleFS) ---
// Books are not loaded into RAM: an index pass stores the byte offset of every
// CHUNK_WORDS-th word, and words are then read from the file one chunk at a time.
const int CHUNK_WORDS = 64;
const size_t MAX_WORD_LEN = 48;     // Longer "words" are truncated
const int MAX_BOOKS = 30;

bool fsReady = false;
std::vector<std::string> bookFiles; // Full paths of .txt files found
int bookSelection = 0;              // Selected entry in the Books list
int openedBookIdx = -2;             // Entry currently loaded (-2 = none)
std::string listMessage = "";       // Error/status line on the Books screen

bool readingFromFile = false;       // false = built-in sample book
File bookFile;
std::vector<uint32_t> chunkOffsets; // Byte offset of the first word of each chunk
int fileWordCount = 0;
std::vector<std::string> chunkWords;
int loadedChunk = -1;

// Chapters: book_converter writes "<New_Page>" on its own line at the start of
// each chapter. The marker is never shown; chapterStarts holds the index of the
// first word of every chapter (always starts with 0).
const char* CHAPTER_MARKER = "<New_Page>";
const size_t CHAPTER_MARKER_LEN = 10;
std::vector<int> chapterStarts = {0};

static inline bool isSeparator(char c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\v';
}

static bool endsWithTxt(const std::string& s) {
    if (s.size() < 4) return false;
    std::string ext = s.substr(s.size() - 4);
    for (auto& ch : ext) ch = tolower(ch);
    return ext == ".txt";
}

// Find every .txt file in the root of the filesystem
void scanBooks() {
    bookFiles.clear();
    if (!fsReady) return;
    File root = LittleFS.open("/");
    if (!root || !root.isDirectory()) return;
    File f = root.openNextFile();
    while (f && (int)bookFiles.size() < MAX_BOOKS) {
        if (!f.isDirectory()) {
            std::string path = f.path();
            if (endsWithTxt(path)) bookFiles.push_back(path);
        }
        f = root.openNextFile();
    }
}

// Opens a .txt file and builds the chunk index. Returns false if the file
// can't be opened or contains no words.
bool openBook(const std::string& path) {
    if (bookFile) bookFile.close();
    chunkOffsets.clear();
    chunkWords.clear();
    fileWordCount = 0;
    loadedChunk = -1;

    bookFile = LittleFS.open(path.c_str(), "r");
    if (!bookFile) return false;

    chapterStarts.clear();
    chapterStarts.push_back(0);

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

    Serial.printf("Opened %s: %d words, %d chapters\n", path.c_str(), fileWordCount, (int)chapterStarts.size());
    if (fileWordCount == 0) {
        bookFile.close();
        return false;
    }
    return true;
}

// Reads the words of chunk `c` from the open file into chunkWords
void loadChunk(int c) {
    chunkWords.clear();
    loadedChunk = c;
    if (c < 0 || c >= (int)chunkOffsets.size()) return;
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

// Display name: "/my_book.txt" -> "my_book"
std::string bookTitle(const std::string& path) {
    std::string name = path;
    size_t slash = name.find_last_of('/');
    if (slash != std::string::npos) name = name.substr(slash + 1);
    if (endsWithTxt(name)) name = name.substr(0, name.size() - 4);
    if (!isValidUTF8(name)) name = latin1ToUTF8(name);
    return name;
}

// --- READING ENGINE ---
int currentWordIndex = 0;
bool isPlaying = false;
int baseWPM = 300;          // Words per minute baseline
int speedMultiplierIdx = 5; // 5 = 100% (range 0 to 10: 50% to 150%)
float speeds[] = {0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f, 1.1f, 1.2f, 1.3f, 1.4f, 1.5f};
const int SPEED_COUNT = sizeof(speeds) / sizeof(speeds[0]);
unsigned long lastWordTime = 0;
bool focusMode = false;     // Hides status/progress bars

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
// SLOWER (18) / FASTER (19) : reading only, speed -/+ 10% (150 to 450 wpm)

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
                } else if (menuSelection == 1) {
                    optionsSelection = 0;
                    currentState = STATE_OPTIONS;
                } else {
                    currentLang = (Lang)((currentLang + 1) % 3);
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
                int c = 0;
                while (c + 1 < (int)chapterStarts.size() && chapterStarts[c + 1] <= currentWordIndex) c++;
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
            if (pressed(BTN_SLOWER) && speedMultiplierIdx > 0) {
                speedMultiplierIdx--;
                changed = true;
            }
            if (pressed(BTN_FASTER) && speedMultiplierIdx < SPEED_COUNT - 1) {
                speedMultiplierIdx++;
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
    float baseDelay = (60.0f / baseWPM) * 1000.0f; // ms per word
    float currentSpeedMult = speeds[speedMultiplierIdx];

    // Length factor: longer words stay slightly longer
    float lengthFactor = 1.0f + (max(0, (int)word.length() - 5) * 0.05f);

    // Punctuation multipliers
    float punctFactor = 1.0f;
    if (!word.empty()) {
        char lastChar = word.back();
        if (lastChar == '.' || lastChar == '!' || lastChar == '?') punctFactor = 2.0f;
        else if (lastChar == ',' || lastChar == ';' || lastChar == ':') punctFactor = 1.5f;
    }

    return (unsigned long)(baseDelay * lengthFactor * punctFactor / currentSpeedMult);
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

void drawHeader(const char* title) {
    oled.setFont(FONT_SMALL);
    oled.drawUTF8(0, 8, title);
    oled.drawHLine(0, 11, SCREEN_W);
}

// --- RENDER SCREENS ---
// The OLED is two-colour: a 16 px yellow band and a 48 px blue area. With the
// screen rotated 180°, the yellow band is at the bottom (y = 48..63).
const int YELLOW_TOP = SCREEN_H - 16;

void drawMenu() {
    oled.setFont(FONT_SMALL);

    // Blue area: the 3 menu entries
    char langItem[32];
    snprintf(langItem, sizeof(langItem), "%s: %s", txt(T_LANG), langCodes[currentLang]);
    const char* items[3] = {txt(T_BOOKS), txt(T_OPTIONS), langItem};
    for (int i = 0; i < menuMaxItems; i++) {
        drawItem(13 + i * 15, items[i], i == menuSelection);
    }

    // Yellow band: a line, then the menu title, centred
    oled.drawHLine(0, YELLOW_TOP + 1, SCREEN_W);
    const char* title = txt(T_MENU);
    oled.drawUTF8((SCREEN_W - oled.getUTF8Width(title)) / 2, SCREEN_H - 3, title);
}

void drawBooksList() {
    int total = (int)bookFiles.size() + 1;  // + built-in sample

    char header[32];
    snprintf(header, sizeof(header), "%s (%d)", txt(T_BOOKS), total);
    drawHeader(header);

    // Scrolling window of up to 4 entries around the selection
    const int visible = 4;
    int first = max(0, min(bookSelection - visible + 1, total - visible));
    first = max(0, min(first, bookSelection));
    for (int i = first; i < min(total, first + visible); i++) {
        std::string name = (i < (int)bookFiles.size()) ? bookTitle(bookFiles[i]) : "Sample (built-in)";
        drawItem(23 + (i - first) * 11, name.c_str(), i == bookSelection);
    }

    // Status line at the very bottom (replaces the 4th entry if needed)
    const char* msg = !fsReady ? "Storage not available" : listMessage.c_str();
    if (msg[0]) {
        oled.setDrawColor(0);
        oled.drawBox(0, 54, SCREEN_W, 10);
        oled.setDrawColor(1);
        oled.drawUTF8(0, 63, msg);
    }
}

void drawOptions() {
    drawHeader(txt(T_OPTIONS));

    char line[40];
    snprintf(line, sizeof(line), "%s: %s", txt(T_THEME), themeNames[currentThemeIndex]);
    drawItem(25, line, optionsSelection == 0);
    snprintf(line, sizeof(line), "%s: %s", txt(T_LANG), langCodes[currentLang]);
    drawItem(38, line, optionsSelection == 1);
}

void drawReading() {
    int total = wordCount();
    if (total == 0) return;

    if (!focusMode) {
        oled.setFont(FONT_SMALL);

        // Top line: progress on the left, speed on the right
        char buf[24];
        int pct = (int)((long long)currentWordIndex * 100 / total);
        snprintf(buf, sizeof(buf), "%d%%", pct);
        oled.drawStr(0, 8, buf);

        snprintf(buf, sizeof(buf), "%dwpm", (int)(baseWPM * speeds[speedMultiplierIdx] + 0.5f));
        oled.drawStr(SCREEN_W - oled.getStrWidth(buf), 8, buf);

        if (!isPlaying) {
            const char* p = txt(T_PAUSED);
            oled.drawUTF8((SCREEN_W - oled.getUTF8Width(p)) / 2, 8, p);
        }

        // Bottom: book progress bar
        const int barY = 58, barH = 6;
        oled.drawFrame(0, barY, SCREEN_W, barH);
        oled.drawBox(0, barY, (int)((long long)currentWordIndex * SCREEN_W / total), barH);
    }

    // Current word, centred. Falls back to smaller fonts for long words.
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
