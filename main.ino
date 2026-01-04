#include <SPI.h>
#include <RF24.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <EEPROM.h>
#include <avr/pgmspace.h>

// ================= PINS =================
#define PIN_ENC_SW   2
#define PIN_ENC_CLK  3
#define PIN_ENC_DT   4
#define PIN_LED_R    5
#define PIN_LED_G    6
#define PIN_CE       7
#define PIN_CSN      8
#define PIN_LED_B    9
#define PIN_BUZZER   10
#define PIN_BTN_SEND A6

// ================= OLED =================
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// ================= RADIO =================
RF24 radio(PIN_CE, PIN_CSN);
const byte address[6] = "00001";

// ================= ALPHABET =================
const char alphabet[] PROGMEM = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _<";
const int alphabetLen = 39;

char getAlphabetChar(int i) {
  return (char)pgm_read_byte(&alphabet[i]);
}

// ================= VARIABLES =================
volatile int encoderPos = 0;
int lastEncoderPos = 0;
int currentSelectionIndex = 0;

char messageBuffer[32] = "";
char lastReceivedMessage[32] = "";
char statusLine[20] = "Pret";

// ================= PARAMÈTRES =================
struct Settings {
  char pseudo[10];
  byte channel;
  byte soundType;
  byte priority;   // 1=Basse 2=Moyenne 3=Haute
  byte initialized;
};
Settings mySettings;

// ================= ÉTATS =================
enum State { STATE_MESSAGERIE, STATE_MENU, STATE_EDIT_PSEUDO };
State currentState = STATE_MESSAGERIE;

// ================= BOUTONS =================
unsigned long lastButtonPress = 0;
bool lastBtnSendState = false;

// ================= PROTOTYPES =================
void afficherInterface();
void afficherSelecteur(int y);
void gererClickCourt();
void envoyerMessage();
void recevoirMessage();
void bipSelonPriorite(byte p);
void chargerParametres();
void sauvegarderParametres();
void isrEncodeur();

// ================= SETUP =================
void setup() {
  Serial.begin(9600);

  pinMode(PIN_ENC_CLK, INPUT);
  pinMode(PIN_ENC_DT, INPUT);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  pinMode(PIN_LED_R, OUTPUT);
  pinMode(PIN_LED_G, OUTPUT);
  pinMode(PIN_LED_B, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);

  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.clearDisplay();

  chargerParametres();

  radio.begin();
  radio.setPALevel(RF24_PA_LOW);
  radio.setDataRate(RF24_1MBPS);
  radio.setChannel(mySettings.channel);
  radio.openReadingPipe(1, address);
  radio.openWritingPipe(address);
  radio.startListening();

  attachInterrupt(digitalPinToInterrupt(PIN_ENC_CLK), isrEncodeur, FALLING);

  afficherInterface();
}

// ================= LOOP =================
void loop() {
  if (radio.available()) recevoirMessage();

  if (encoderPos != lastEncoderPos) {
    int dir = (encoderPos > lastEncoderPos) ? 1 : -1;
    lastEncoderPos = encoderPos;

    if (currentState == STATE_MENU) {
      currentSelectionIndex += dir;
      if (currentSelectionIndex < 0) currentSelectionIndex = 3;
      if (currentSelectionIndex > 3) currentSelectionIndex = 0;
    } else {
      currentSelectionIndex += dir;
      if (currentSelectionIndex < 0) currentSelectionIndex = alphabetLen - 1;
      if (currentSelectionIndex >= alphabetLen) currentSelectionIndex = 0;
    }
    afficherInterface();
  }

  // Bouton encodeur
  if (digitalRead(PIN_ENC_SW) == LOW && millis() - lastButtonPress > 300) {
    unsigned long t0 = millis();
    while (digitalRead(PIN_ENC_SW) == LOW);
    if (millis() - t0 > 800) {
      if (currentState == STATE_MESSAGERIE) {
        currentState = STATE_MENU;
        currentSelectionIndex = 0;
      } else {
        sauvegarderParametres();
        currentState = STATE_MESSAGERIE;
        strcpy(statusLine, "OK");
      }
    } else {
      gererClickCourt();
    }
    lastButtonPress = millis();
    afficherInterface();
  }

  // Bouton envoi
  bool pressed = analogRead(PIN_BTN_SEND) < 500;
  if (pressed && !lastBtnSendState && currentState == STATE_MESSAGERIE) {
    envoyerMessage();
  }
  lastBtnSendState = pressed;
}

// ================= LOGIQUE =================
void gererClickCourt() {
  char c = getAlphabetChar(currentSelectionIndex);

  if (currentState == STATE_MESSAGERIE) {
    int l = strlen(messageBuffer);
    if (c == '<' && l > 0) messageBuffer[l - 1] = 0;
    else if (l < 30 && c != '<') {
      messageBuffer[l] = c;
      messageBuffer[l + 1] = 0;
    }
  }
  else if (currentState == STATE_MENU) {
    if (currentSelectionIndex == 0) mySettings.channel++;
    if (currentSelectionIndex == 1) mySettings.soundType = mySettings.soundType % 3 + 1;
    if (currentSelectionIndex == 2) mySettings.priority = mySettings.priority % 3 + 1;
    if (currentSelectionIndex == 3) {
      currentState = STATE_EDIT_PSEUDO;
      currentSelectionIndex = 0;
    }
  }
  else if (currentState == STATE_EDIT_PSEUDO) {
    int l = strlen(mySettings.pseudo);
    if (c == '<' && l > 0) mySettings.pseudo[l - 1] = 0;
    else if (l < 9 && c != '<') {
      mySettings.pseudo[l] = c;
      mySettings.pseudo[l + 1] = 0;
    }
  }
}

void isrEncodeur() {
  if (digitalRead(PIN_ENC_DT)) encoderPos++;
  else encoderPos--;
}

// ================= RADIO =================
void envoyerMessage() {
  if (!strlen(messageBuffer)) return;

  radio.stopListening();
  bipSelonPriorite(mySettings.soundType); // ✅ bip d’envoi selon le son choisi


  char payload[32] = "";

  if (mySettings.priority == 1) strcat(payload, "[B] ");
  else if (mySettings.priority == 2) strcat(payload, "[M] ");
  else strcat(payload, "[H] ");

  strncat(payload, mySettings.pseudo, 31);
  strncat(payload, ": ", 31);
  strncat(payload, messageBuffer, 31);

  radio.write(&payload, sizeof(payload));
  radio.startListening();

  strcpy(statusLine, "Envoye");
  messageBuffer[0] = 0;
  afficherInterface();
}

void recevoirMessage() {
  radio.read(&lastReceivedMessage, sizeof(lastReceivedMessage));

  digitalWrite(
    lastReceivedMessage[1] == 'H' ? PIN_LED_R :
    lastReceivedMessage[1] == 'M' ? PIN_LED_B :
    PIN_LED_G, HIGH
  );

  bipSelonPriorite(mySettings.soundType); // ✅ utilise le son choisi dans le menu

  

  delay(200);
  digitalWrite(PIN_LED_R, LOW);
  digitalWrite(PIN_LED_G, LOW);
  digitalWrite(PIN_LED_B, LOW);

  strcpy(statusLine, "Recu");
  afficherInterface();
}

// ================= SON =================
void bipSelonPriorite(byte p) {
  int f = p == 1 ? 1000 : p == 2 ? 1500 : 2000;
  int d = p == 1 ? 100 : p == 2 ? 200 : 300;
  tone(PIN_BUZZER, f, d);
}

// ================= EEPROM =================
void chargerParametres() {
  EEPROM.get(0, mySettings);
  if (mySettings.initialized != 42) {
    strcpy(mySettings.pseudo, "USER");
    mySettings.channel = 1;
    mySettings.soundType = 1;
    mySettings.priority = 2;
    mySettings.initialized = 42;
    sauvegarderParametres();
  }
}

void sauvegarderParametres() {
  EEPROM.put(0, mySettings);
}

// ================= AFFICHAGE =================
void afficherInterface() {
  display.clearDisplay();

  display.fillRect(0, 0, 128, 10, WHITE);
  display.setTextColor(BLACK);
  display.setCursor(2, 1);
  display.print("CH:");
  display.print(mySettings.channel);
  display.print(" P:");
  display.print(mySettings.priority == 1 ? "B" :
                mySettings.priority == 2 ? "M" : "H");

  display.setTextColor(WHITE);

  if (currentState == STATE_MESSAGERIE) {
    display.setCursor(0, 12);
    display.print("Message:");
    display.println(lastReceivedMessage);

    display.drawLine(0, 35, 128, 35, WHITE);

    display.setCursor(0, 38);
    display.print("> ");
    display.println(messageBuffer);

    afficherSelecteur(54);
  }
  else if (currentState == STATE_MENU) {
    display.setCursor(0, 18);
    display.print(currentSelectionIndex == 0 ? "> " : "  ");
    display.println("Canal");

    display.print(currentSelectionIndex == 1 ? "> " : "  ");
    display.println("Son");

    display.print(currentSelectionIndex == 2 ? "> " : "  ");
    display.println("Priorite");

    display.print(currentSelectionIndex == 3 ? "> " : "  ");
    display.println("Pseudo");
  }
  else {
    display.setCursor(0, 20);
    display.println("Edit pseudo:");
    display.setCursor(0, 35);
    display.print(mySettings.pseudo);
    display.print("_");
    afficherSelecteur(54);
  }

  display.display();
}

void afficherSelecteur(int y) {
  display.setCursor(0, y);
  display.print("Choix:[");
  display.setTextSize(2);
  display.print(getAlphabetChar(currentSelectionIndex));
  display.setTextSize(1);
  display.print("]");
}
