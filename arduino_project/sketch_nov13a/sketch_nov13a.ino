#include <TFT_eSPI.h> // Inclusion de la bibliothèque pour l'écran
#include <SPI.h>

// Création de l'objet pour piloter l'écran
TFT_eSPI tft = TFT_eSPI();

// Broches des boutons de la T-Display (ESP32 d'origine)
// Bouton 1 = GPIO 0, Bouton 2 = GPIO 35 (actifs à l'état BAS)
// Le 3e bouton (RST) redémarre la puce : il ne peut pas être lu par le programme.
// Si tu ajoutes un bouton externe, mets son numéro de GPIO ici (sinon laisse -1).
const int BOUTONS[3] = { 0, 35, -1 };

// GPIO libres du connecteur de la T-Display, surveillés pour une mise à la masse.
// Exclues : écran (4,5,16,18,19,23), boutons (0,35), batterie (14,34),
// flash (6-11), USB série (1,3), et 36-39 (pas de pull-up interne -> flottantes).
const int PINS_GPIO[] = { 2, 12, 13, 15, 17, 21, 22, 25, 26, 27, 32, 33 };
const int NB_PINS = sizeof(PINS_GPIO) / sizeof(PINS_GPIO[0]);

// Dernier événement : 0 = aucun, 1..3 = bouton, 100 + n = GPIO n
int dernierBouton = 0;
int boutonAffiche = -1; // force le premier affichage

void afficher(const char* texte) {
  tft.fillScreen(TFT_BLACK);
  tft.drawString(texte, tft.width() / 2, tft.height() / 2);
}

void setup() {
  Serial.begin(115200);

  // Configuration des boutons
  for (int i = 0; i < 3; i++) {
    if (BOUTONS[i] < 0) continue;
    // GPIO 34 à 39 n'ont pas de pull-up interne (la carte en a un externe)
    if (BOUTONS[i] >= 34) pinMode(BOUTONS[i], INPUT);
    else                  pinMode(BOUTONS[i], INPUT_PULLUP);
  }

  // Configuration des GPIO libres : pull-up interne, actives à l'état BAS
  for (int i = 0; i < NB_PINS; i++) {
    pinMode(PINS_GPIO[i], INPUT_PULLUP);
  }

  // Initialisation de l'écran TFT
  tft.init();
  tft.setRotation(1);                     // Mode paysage (240x135)
  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);             // Texte centré sur le point donné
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

  // Ne redessiner que si quelque chose a changé (évite le scintillement)
  if (dernierBouton != boutonAffiche) {
    boutonAffiche = dernierBouton;
    char texte[20];
    if (dernierBouton >= 100) {
      snprintf(texte, sizeof(texte), "pio pin %d", dernierBouton - 100);
    } else if (dernierBouton > 0) {
      snprintf(texte, sizeof(texte), "Button %d", dernierBouton);
    } else {
      snprintf(texte, sizeof(texte), "Press...");
    }
    afficher(texte);
    Serial.printf("Dernier evenement : %s\n", texte);
  }

  delay(20); // petit anti-rebond
}