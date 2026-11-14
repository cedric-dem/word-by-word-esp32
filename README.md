# word-by-word-esp32

goal is to make a word by word reader, using esp32 (lilygo t display ? not sure for now)

## book converter

convert epub file to text files, then to "optimized" text files (words are given an id, to avoid redundant data, as
esp32 usually have 4 Mo of rom)

### phase 1 : convert epub file to txt file

just extraction of raw text to txt files

### phase 2 : optimization of the files using dictionary

## arduino ide project

project to flash on the esp-32

### physical

#### buttons :

hide / switch layout
back/main menu

prev chapter
next chapter

faster
slower

+10 w
-10w

pause/play

#### screen

#### software

C++ code
should be able to read either directly txt files, OR optimized custom format (wof, words optimization format)