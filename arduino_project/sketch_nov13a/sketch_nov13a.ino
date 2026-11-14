#include <U8g2lib.h> // Bibliothèque pour l'écran OLED
#include <Wire.h>

// Écran OLED 0.96" SSD1306 128x64 de l'ideaspark, en I2C (adresse 0x3C)
// SDA = GPIO 21, SCL = GPIO 22
const int OLED_SDA = 21;
const int OLED_SCL = 22;
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// Boutons de l'ideaspark : seul BOOT (GPIO 0, actif à l'état BAS) est lisible.
// EN/RST redémarre la puce : il ne peut pas être lu par le programme.
// Si tu ajoutes un bouton externe, mets son numéro de GPIO ici (sinon laisse -1).
const int BOUTONS[3] = { 0, -1, -1 };

// GPIO libres de l'ideaspark, surveillées pour une mise à la masse.
// Exclues : écran I2C (21,22), bouton BOOT (0), LED intégrée possible (2),
// flash (6-11), USB série (1,3), 12 (strapping : peut bloquer le boot),
// et 34-39 (pas de pull-up interne -> flottantes).
const int PINS_GPIO[] = { 4, 5, 13, 14, 15, 16, 17, 18, 19, 23, 25, 26, 27, 32, 33 };
const int NB_PINS = sizeof(PINS_GPIO) / sizeof(PINS_GPIO[0]);

// Dernier événement : 0 = aucun, 1..3 = bouton, 100 + n = GPIO n
int dernierBouton = 0;
int boutonAffiche = -1; // force le premier affichage
char texteBouton[20] = "Press...";

// Liste de mots affichés un par un au centre de l'écran (modifiable)
const char* MOTS[] = { "this", "is", "the", "story", "of", "john", "jones" };
const int NB_MOTS = sizeof(MOTS) / sizeof(MOTS[0]);
const unsigned long DUREE_MOT_MS = 1000; // durée d'affichage de chaque mot

int motActuel = 0;
unsigned long debutMot = 0; // instant (millis) où le mot actuel est apparu

void afficher(const char* bouton) {
  oled.clearBuffer();

  // Petite police pour les infos en haut et en bas
  oled.setFont(u8g2_font_6x10_tr);
  // Niveau de batterie en haut à gauche (valeur fixe pour l'instant)
  oled.drawStr(0, 8, "battery 42%");                         // 8 = ligne de base en haut
  // Dernier bouton appuyé en bas à gauche
  oled.drawStr(0, oled.getDisplayHeight() - 2, bouton);      // -2 = place pour les jambages

  // Mot actuel, centré
  const char* centre = MOTS[motActuel];
  oled.setFont(u8g2_font_logisoso16_tr);
  int x = (oled.getDisplayWidth() - oled.getStrWidth(centre)) / 2;
  oled.drawStr(x, 40, centre); // 40 = ligne de base, texte centré verticalement
  oled.sendBuffer();
}

void setup() {
  Serial.begin(115200);

  // Configuration des boutons
  for (int i = 0; i < 3; i++) {
    if (BOUTONS[i] < 0) continue;
    // GPIO 34 à 39 n'ont pas de pull-up interne
    if (BOUTONS[i] >= 34) pinMode(BOUTONS[i], INPUT);
    else                  pinMode(BOUTONS[i], INPUT_PULLUP);
  }

  // Configuration des GPIO libres : pull-up interne, actives à l'état BAS
  for (int i = 0; i < NB_PINS; i++) {
    pinMode(PINS_GPIO[i], INPUT_PULLUP);
  }

  // Initialisation de l'écran OLED
  Wire.begin(OLED_SDA, OLED_SCL);
  oled.begin();
  debutMot = millis();
}

void loop() {
  // Lecture des boutons : le dernier appuyé est mémorisé
  for (int i = 0; i < 3; i++) {
    if (BOUTONS[i] < 0) continue;
    if (digitalRead(BOUTONS[i]) == LOW) {
      dernierBouton = i + 1;
    }
  }

  // Lecture des GPIO libres : une broche reliée à GND est mémorisée
  for (int i = 0; i < NB_PINS; i++) {
    if (digitalRead(PINS_GPIO[i]) == LOW) {
      dernierBouton = 100 + PINS_GPIO[i];
    }
  }

  bool redessiner = false;

  // Passage au mot suivant après DUREE_MOT_MS (sans bloquer la lecture des boutons)
  if (millis() - debutMot >= DUREE_MOT_MS) {
    debutMot += DUREE_MOT_MS;
    motActuel = (motActuel + 1) % NB_MOTS; // revient au début après le dernier mot
    redessiner = true;
  }

  // Mise à jour du texte du bouton si un nouvel appui a eu lieu
  if (dernierBouton != boutonAffiche) {
    boutonAffiche = dernierBouton;
    if (dernierBouton >= 100) {
      snprintf(texteBouton, sizeof(texteBouton), "pin %d", dernierBouton - 100);
    } else if (dernierBouton > 0) {
      snprintf(texteBouton, sizeof(texteBouton), "Button %d", dernierBouton);
    } else {
      snprintf(texteBouton, sizeof(texteBouton), "Press...");
    }
    Serial.printf("Dernier evenement : %s\n", texteBouton);
    redessiner = true;
  }

  // Ne redessiner que si quelque chose a changé
  if (redessiner) {
    afficher(texteBouton);
  }

  delay(20); // petit anti-rebond
}
