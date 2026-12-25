//==============================================
// Recharge 1 Pile Alcaline de type AA/ AAA
// Ecran SSD1306 de 128x32 pixels 
// I2C : SCL -> A5 | SDA -> A4
// ira3ecyod@mozmail.com
//==============================================

#include <Wire.h>
#include "SSD1306Ascii.h"
#include "SSD1306AsciiWire.h"

#define I2C_ADDRESS 0x3C

const int pulsepile = 7; // Pin D4
const int pinVpile = A0; // Point milieu du pont diviseur (2x 100k + 100nF)

// Pins de sélection du temps de repos
const int pinSel1 = 5;  // Pin D2
const int pinSel2 = 6;  // Pin D3


// Paramètres de charge, de repos et de sécurité
const float TENSION_MIN = 1.20;             // 0% sur la barre de progression
const float TENSION_FIN = 1.60;             // Seuil de déclenchement fin de passe
const float TENSION_SECURITE = 1.75;        // Plafond de sécurité absolu en impulsion
const float TENSION_REPOS_OK = 1.45;        // Tension minimale validée après repos
const float TENSION_REPOS_NO_CHARGE = 1.50; // Seuil pas de charge au démarrage
const int CYCLES_MIN_REPRISE = 60;          // ~2 min 30 de charge minimum lors des reprises
const int MAX_PASSES = 10;                   // Nombre de passes avant arrêt

// Sécurité Timeout : arrêt automatique après 3 heures (3 * 3600 * 1000 ms)
const unsigned long TIMEOUT_MAX_MS = 3UL * 3600UL * 1000UL;

// Étalonnage à mettre à jour selon chaque montage
const float VREF_INTERNE = 1.086; // Mesuré sur la broche AREF
const float FACTEUR_PONT = 2.10;  // Calibré d'après la mesure réelle sur A0 VBATT

int TEMPS_REPOS_SEC = 600; // par défaut 10mn
int nbPasses = 0;
int cyclesDansLaPasse = 0;
bool chargeTerminee = false;

SSD1306AsciiWire oled;


// Lit l'état des broches D2 et D3 pour fixer TEMPS_REPOS_SEC
void lireSelecteurRepos() {
  int etatA1 = digitalRead(pinSel1); // 1 si ouvert, 0 si relié à GND
  int etatA2 = digitalRead(pinSel2); // 1 si ouvert, 0 si relié à GND

  if (etatA1 == HIGH && etatA2 == HIGH) {
    TEMPS_REPOS_SEC = 600; // 10 minutes (A1=1, A2=1)
  } else if (etatA1 == HIGH && etatA2 == LOW) {
    TEMPS_REPOS_SEC = 900; // 15 minutes (A1=1, A2=0)
  } else if (etatA1 == LOW && etatA2 == HIGH) {
    TEMPS_REPOS_SEC = 300; // 5 minutes (A1=0, A2=1)
  } else {
    TEMPS_REPOS_SEC = 1200; // 20 minutes (A1=0, A2=0)
  }
}



// Affiche le temps écoulé sur la ligne 0 (ex. "Temps : 01h 12m 34s")
void afficherTempsEcoule() {
  unsigned long totalSec = millis() / 1000UL;
  int heures = totalSec / 3600UL;
  int minutes = (totalSec % 3600UL) / 60UL;
  int secondes = totalSec % 60UL;

  oled.set1X();
  oled.setCursor(0, 0);
  oled.print("Temps : ");
  if (heures < 10) oled.print("0");
  oled.print(heures);
  oled.print("h ");
  if (minutes < 10) oled.print("0");
  oled.print(minutes);
  oled.print("m ");
  if (secondes < 10) oled.print("0");
  oled.print(secondes);
  oled.print("s");
  oled.clearToEOL();
}

// Affiche l'état en cours, la passe et le temps de repos configuré sur la ligne 3
void afficherEtatEnCours() {
  oled.setCursor(0, 3);
  oled.print("Charge (");
  oled.print(nbPasses + 1);
  oled.print("/");
  oled.print(MAX_PASSES);
  oled.print(") Rep:");
  oled.print(TEMPS_REPOS_SEC / 60);
  oled.print("m");
  oled.clearToEOL();
}

// Dessine une barre graphique pleine sur toute la largeur (128 px)
void afficherBarreGraphique(uint8_t ligne, int pourcentage) {
  pourcentage = constrain(pourcentage, 0, 100);
  int pixelsPleins = map(pourcentage, 0, 100, 0, 124);

  oled.setCursor(0, ligne);

  // Bordure gauche
  oled.ssd1306WriteRam(0xFF);
  oled.ssd1306WriteRam(0xFF);

  // Intérieur de la barre
  for (int x = 0; x < 124; x++) {
    if (x < pixelsPleins) {
      oled.ssd1306WriteRam(0xBD); // Remplissage
    } else {
      oled.ssd1306WriteRam(0x81); // Vide
    }
  }

  // Bordure droite
  oled.ssd1306WriteRam(0xFF);
  oled.ssd1306WriteRam(0xFF);
}

void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(pulsepile, OUTPUT);
  digitalWrite(pulsepile, HIGH); // Sécurité : charge coupée au démarrage

  // Activation des pull-up internes sur A1 et A2 (1 par défaut, 0 si relié à GND)
  pinMode(pinSel1, INPUT_PULLUP);
  pinMode(pinSel2, INPUT_PULLUP);
  lireSelecteurRepos();

  analogReference(INTERNAL); // Référence stable 1.086V
  delay(50);                 // Stabilisation référence + condensateur 100nF
  analogRead(pinVpile);      // Lecture à vide pour stabiliser l'ADC
  analogRead(pinVpile);

  Wire.begin();
  oled.begin(&Adafruit128x32, I2C_ADDRESS);
  oled.setFont(Adafruit5x7);

  oled.clear();
  afficherTempsEcoule();

  // Mesure initiale à vide
  long sommeInit = 0;
  for (int k = 0; k < 10; k++) {
    sommeInit += analogRead(pinVpile);
    delay(2);
  }
  float vInitiale = (sommeInit / 10.0) * (VREF_INTERNE / 1023.0) * FACTEUR_PONT;

  // Vérifie immédiatement si la pile est déjà >= 1.50 V
  if (vInitiale >= TENSION_REPOS_NO_CHARGE) {
    chargeTerminee = true;
    int pctInit = constrain(map((int)(vInitiale * 100), (int)(TENSION_MIN * 100), (int)(TENSION_FIN * 100), 0, 100), 0, 100);

    oled.setCursor(0, 1);
    oled.print("Tension: ");
    oled.print(vInitiale, 2);
    oled.print("V ");
    oled.print(pctInit);
    oled.print("%");
    oled.clearToEOL();

    afficherBarreGraphique(2, pctInit);

    oled.setCursor(0, 3);
    oled.print("Pile OK --> V >= 1V50");
    oled.clearToEOL();
  } else {
    afficherEtatEnCours();
  }
}

void loop() {
  // Arrêt si charge terminée (ou si pile déjà OK au départ)
  if (chargeTerminee) {
    digitalWrite(pulsepile, HIGH);
    digitalWrite(LED_BUILTIN, HIGH);
    return;
  }

  // Sécurité Timeout : arrêt automatique après 3 heures de fonctionnement
  if (millis() >= TIMEOUT_MAX_MS) {
    chargeTerminee = true;
    digitalWrite(pulsepile, HIGH);
    afficherTempsEcoule();
    oled.setCursor(0, 3);
    oled.print("Arret : Timeout 3h");
    oled.clearToEOL();
    return;
  }


  // 1. Cycle de 25 impulsions de charge
  // Temps de charge de 90ms suivi d'un temps de récupération de 10ms
  unsigned int somme = 0;
  for (int i = 0; i < 25; i++) {
    digitalWrite(pulsepile, LOW);  // Charge ON
    delay(90);
    digitalWrite(pulsepile, HIGH); // Charge OFF
    delay(10);
    somme += analogRead(pinVpile);
  }
  cyclesDansLaPasse++;

  // 2. Moyenne de 25 lectures pour une valeur stable
  float lectureMoyenne = somme / 25.0;

  // 3. Calcul de la tension réelle
  float voltage = lectureMoyenne * (VREF_INTERNE / 1023.0) * FACTEUR_PONT;

  // 4. Calcul du pourcentage (1.20V = 0% -> 1.60V = 100%)
  int pourcent = map((int)(voltage * 100), (int)(TENSION_MIN * 100), (int)(TENSION_FIN * 100), 0, 100);
  pourcent = constrain(pourcent, 0, 100);

  // Ligne 0 : Temps écoulé
  afficherTempsEcoule();

  // Ligne 1 : Affichage Tension et pourcentage
  oled.setCursor(0, 1);
  oled.print("Tension: ");
  oled.print(voltage, 2);
  oled.print("V ");
  oled.print(pourcent);
  oled.print("%");
  oled.clearToEOL();

  // Ligne 2 : Barre de progression graphique
  afficherBarreGraphique(2, pourcent);

  // 5. Détection <pas de pile> ou pile HS (< 1.0 V)
  if (voltage < 1.0) {
    digitalWrite(pulsepile, HIGH);
    oled.setCursor(0, 3);
    oled.print("Pas de pile / Pile HS");
    oled.clearToEOL();
    while (1);
  }

  // 6. Vérification de fin de passe :
  bool pretPourRepos = (nbPasses == 0 && voltage >= TENSION_FIN) ||
                       (nbPasses > 0 && cyclesDansLaPasse >= CYCLES_MIN_REPRISE && voltage >= TENSION_FIN) ||
                       (voltage >= TENSION_SECURITE);

  if (pretPourRepos) {
    digitalWrite(pulsepile, HIGH); // Coupe les impulsions pendant le repos
    cyclesDansLaPasse = 0;
    nbPasses++;

    // Temps de repos avec suivi en direct du temps écoulé, de la tension et du décompte
    float vRepos = 0;
    for (int sec = TEMPS_REPOS_SEC; sec > 0; sec--) {
      afficherTempsEcoule();

      vRepos = analogRead(pinVpile) * (VREF_INTERNE / 1023.0) * FACTEUR_PONT;
      int pctRepos = constrain(map((int)(vRepos * 100), (int)(TENSION_MIN * 100), (int)(TENSION_FIN * 100), 0, 100), 0, 100);

      oled.setCursor(0, 1);
      oled.print("Tension: ");
      oled.print(vRepos, 2);
      oled.print("V ");
      oled.print(pctRepos);
      oled.print("%");
      oled.clearToEOL();

      afficherBarreGraphique(2, pctRepos);

      oled.setCursor(0, 3);
      oled.print("Phase Repos : ");
      oled.print(sec);
      oled.print("s");
      oled.clearToEOL();

      delay(1000);
    }

    // Controle après le temps de repos
    afficherTempsEcoule();
    if (vRepos >= TENSION_REPOS_OK) {
      chargeTerminee = true;
      oled.setCursor(0, 3);
      oled.print("Charge terminee !");
      oled.clearToEOL();
    } else if (nbPasses >= MAX_PASSES) {
      chargeTerminee = true;
      oled.setCursor(0, 3);
      oled.print("Fin (pile fatiguee)");
      oled.clearToEOL();
    } else {
      afficherEtatEnCours();
    }
  } else {
    afficherEtatEnCours();
    digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
  }
}
