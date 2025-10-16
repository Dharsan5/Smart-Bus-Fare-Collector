#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Keypad.h>

// ---------- WiFi Credentials ----------
const char* ssid = "luna";
const char* password = "sowndhar";

// ---------- Google Sheets Script URL ----------
const char* scriptUrl = "https://script.google.com/macros/s/AKfycbz8Li5T8Lo5f4DpQkGApnc98j-_hVThjoHpDewqe0W8iU01cKj1xbtUhJOpSAQnemq/exec";

// ---------- RFID Pins ----------
#define RST_PIN 15
#define SS_PIN 5

// ---------- LED Pin ----------
#define LED_PIN 2

// ---------- Keypad Setup ----------
const byte ROWS = 4;
const byte COLS = 4;
char keys[ROWS][COLS] = {
  {'1','2','3','A'},
  {'4','5','6','B'},
  {'7','8','9','C'},
  {'*','0','#','D'}
};
byte rowPins[ROWS] = {13, 12, 14, 27};
byte colPins[COLS] = {26, 25, 33, 32};

Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);
MFRC522 mfrc522(SS_PIN, RST_PIN);
MFRC522::MIFARE_Key key;

// ---------- Data Blocks ----------
const int NAME_BLOCK = 4;
const int BALANCE_BLOCK = 5;

// ---------- System Variables ----------
unsigned long entryTime = 0;
bool isOnBus = false;  // Track if passenger is on bus
int passengers = 0;
float fareRate = 10.0; // ₹10 per minute per passenger
String inputBuffer = "";

// ---------- Struct to hold cardholder data ----------
struct Cardholder {
  String uid;
  String name;
  int balance;
};

// ---------- Predefined registered cardholders ----------
const int NUM_REGISTERED_CARDS = 3;
Cardholder registeredCards[NUM_REGISTERED_CARDS] = {
  {"237E5427", "White", 2000},  // UID: 23 7E 54 27
  {"53EB7314", "Blue", 1500},   // UID: 53 EB 73 14
  {"B6FA90E4", "Luna", 1000}    // UID: B6 FA 90 E4
};

// ---------- Setup ----------
void setup() {
  Serial.begin(9600);
  SPI.begin();
  mfrc522.PCD_Init();
  pinMode(LED_PIN, OUTPUT);

  // Connect to WiFi
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected");

  // Initialize default MIFARE key
  for (byte i = 0; i < 6; i++) key.keyByte[i] = 0xFF;
}

// ---------- Main Loop ----------
void loop() {
  handleKeypadInput();

  if (!mfrc522.PICC_IsNewCardPresent() || !mfrc522.PICC_ReadCardSerial())
    return;

  // Card detected - start processing
  digitalWrite(LED_PIN, LOW);
  Serial.println("\n** Card Detected **");

  String scannedUID = getUID();
  Serial.print("Scanned UID: ");
  Serial.println(scannedUID);

  Cardholder* card = findCardholder(scannedUID);

  if (card == NULL) {
    Serial.println("Card not registered!");
    blinkLED(3, 300);
    mfrc522.PICC_HaltA();
    mfrc522.PCD_StopCrypto1();
    return;
  }

  Serial.print("Welcome, ");
  Serial.println(card->name);
  Serial.print("Balance: ₹");
  Serial.println(card->balance);

  if (!isOnBus) {
    // First scan - boarding
    entryTime = millis();
    isOnBus = true;
    passengers = 0;
    Serial.println("Boarding recorded. Please scan again when exiting.");
    Serial.println("Enter passenger count and press #");

    while (passengers == 0) {
      handleKeypadInput();
      delay(100);
    }
  } 
  else {
    // Second scan - exiting
    unsigned long exitTime = millis();
    unsigned long durationMinutes = (exitTime - entryTime) / 60000;
    if (durationMinutes == 0) durationMinutes = 1; // Minimum 1 minute fare

    float totalFare = fareRate * durationMinutes * passengers;

    // Check balance
    if (card->balance < totalFare) {
      Serial.println("Insufficient balance for this trip!");
      blinkLED(5, 200);
      mfrc522.PICC_HaltA();
      mfrc522.PCD_StopCrypto1();
      isOnBus = false;
      passengers = 0;
      return;
    }

    // Update balance
    card->balance -= totalFare;
    writeIntToBlock(BALANCE_BLOCK, card->balance);

    // Log transaction to Google Sheets
    String url = String(scriptUrl) +
      "?time=" + String(entryTime) +
      "&uid=" + card->uid +
      "&name=" + URLEncode(card->name) +
      "&old_balance=" + String(card->balance + totalFare) +
      "&passengers=" + String(passengers) +
      "&duration=" + String(durationMinutes) +
      "&fare=" + String(totalFare) +
      "&new_balance=" + String(card->balance);

    sendToGoogleSheets(url);

    Serial.println("\nTransaction Complete:");
    Serial.print("Duration: "); Serial.print(durationMinutes); Serial.println(" minutes");
    Serial.print("Fare: ₹"); Serial.println(totalFare);
    Serial.print("New Balance: ₹"); Serial.println(card->balance);

    isOnBus = false;
    passengers = 0;
  }

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();
  delay(2000); // Debounce delay
}

// ---------- Helper Functions ----------
Cardholder* findCardholder(String uid) {
  for (int i = 0; i < NUM_REGISTERED_CARDS; i++) {
    if (registeredCards[i].uid.equalsIgnoreCase(uid)) return &registeredCards[i];
  }
  return NULL;
}

String getUID() {
  String uidStr = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    if (mfrc522.uid.uidByte[i] < 0x10) uidStr += "0";
    uidStr += String(mfrc522.uid.uidByte[i], HEX);
  }
  uidStr.toUpperCase();
  return uidStr;
}

void handleKeypadInput() {
  char key = keypad.getKey();
  if (key) {
    if (key == '#') {
      passengers = inputBuffer.toInt();
      if (passengers <= 0) passengers = 1;
      Serial.print("\nPassengers set to: ");
      Serial.println(passengers);
      inputBuffer = "";
    } else if (key >= '0' && key <= '9') {
      inputBuffer += key;
      Serial.print(key);
    }
  }
}

void blinkLED(int count, int duration) {
  for (int i = 0; i < count; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(duration);
    digitalWrite(LED_PIN, LOW);
    delay(duration);
  }
}

String URLEncode(String str) {
  String encoded = "";
  for (unsigned int i = 0; i < str.length(); i++) {
    char c = str[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
      encoded += c;
    else {
      encoded += '%';
      char hex[3];
      sprintf(hex, "%02X", c);
      encoded += hex;
    }
  }
  return encoded;
}

void writeIntToBlock(int blockNum, int value) {
  byte buffer[16] = {0};
  String(value).getBytes(buffer, 16);
  writeBlock(blockNum, buffer);
}

void writeBlock(int blockNum, byte data[]) {
  if (mfrc522.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, blockNum, &key, &(mfrc522.uid)) == MFRC522::STATUS_OK) {
    mfrc522.MIFARE_Write(blockNum, data, 16);
  }
}

void sendToGoogleSheets(String url) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(url);
    int httpCode = http.GET();
    if (httpCode > 0) {
      Serial.println("Data logged to Google Sheets");
    } else {
      Serial.println("Error sending data");
    }
    http.end();
  }
}
