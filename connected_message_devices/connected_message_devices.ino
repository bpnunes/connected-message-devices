/*
  ============================================================================
  DEVICE A and B - two connected pocket devices
  ESP8266 NodeMCU + 0.96" SSD1306 OLED + 2 buttons + 1 LED
  ============================================================================

  What it does
    - Standby: blinking eyes with a smile; press a button for the menu
    - Menu: Draw pad / Canvas / Games / Messages / Clocks / Wi-Fi
    - Draw pad: draw on your phone, it shows on the OLED, and you can send the
      drawing to the other device
    - Canvas: one picture that you both draw on (draw on your phone)
    - Games: Dino, Snake and Flappy bird (scores shared between the devices),
      Tic-tac-toe against the other device, Hangman (the other person sends the word)
    - Messages: send a feeling, "Thinking of you" (lights the other LED),
      send a preset message, read your inbox, last drawing, a status message
    - Clocks: the time in both cities
    - Messages, lights, drawings, feelings and scores that arrive while a device
      is off wait in the cloud and arrive when it is switched on again
    - Wi-Fi: change the network from the device itself (setup page)
    - A small heart on the eyes when the other device is on
    - Phone page (http://device-a.local or device-b.local): draw pad and shared
      canvas, preset messages, status message, hangman word, cloud settings,
      update the software over Wi-Fi, status

  Controls (everywhere)
    A = next item / action        B = select / confirm
    In games: hold A + B together for half a second to pause

  Wiring (NodeMCU pin labels)
    OLED VCC -> 3V3     OLED GND -> G     OLED SCL -> D1     OLED SDA -> D2
    Button A: D5 and G
    Button B: D6 and G
    LED: D0 -> 220 ohm resistor -> LED long leg, LED short leg -> G

  Libraries to install (Arduino IDE -> Library Manager)
    Adafruit SSD1306 (and "Install all" for Adafruit GFX + BusIO)
    WiFiManager            by tzapu
    WebSockets             by Markus Sattler
    MQTT                   by Joel Gaehwiler
  (ESP8266WebServer, ESP8266mDNS, EEPROM and Wire come with the ESP8266 board package)

  The draw pad web page is adapted from the "OLED Draw Pad" project by
  Tech By Nandhu (MIT License).
  ============================================================================
*/

#include <ESP8266WiFi.h>
#include <WiFiClientSecure.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <Updater.h>
#include <time.h>
#include <WiFiManager.h>
#include <WebSocketsServer.h>
#include <MQTT.h>
#include <EEPROM.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ===========================================================================
// SETTINGS - the only part you need to edit
// ===========================================================================

// Flash the Amsterdam device with 0 and the Bonaire device with 1
#define DEVICE_SIDE 0

// Names shown on the screens (keep them short, no accents)
const char* NAME_SIDE_0 = "Alex";
const char* NAME_SIDE_1 = "Sam";

// Your EMQX Serverless broker on the internet.
// Type your own username and password between the quotes (on BOTH devices).
// Later you can change all of this on the phone page (Cloud tab) instead.
const char* MQTT_HOST = "YOUR-BROKER-ADDRESS";   // no https://, no port
const int   MQTT_PORT = 8883;                                      // encrypted port
const char* MQTT_USER = "YOUR-USERNAME";
const char* MQTT_PASS = "YOUR-PASSWORD";

// A private "room name" for the two devices. Must be IDENTICAL on both.
// Change it to something random, letters and numbers only.
const char* PAIR_ID = "device/CHANGE-ME";

// Software version shown on the phone page. Change it every time you build a
// new version, so you can see on the Status tab that the update arrived.
const char* FIRMWARE_VERSION = "1.3.3";

// PIN you type on the phone page before it may install a new version
// (over the air). Change it to your own numbers.
const char* OTA_PIN = "CHANGE-ME";

// The ORIGINAL messages (max 21 characters each, no accents).
// You can change them any time from the phone page (Messages tab);
// these are only used the first time and for "Defaults".
const int PRESET_COUNT = 7;
const char* presetDefaults[PRESET_COUNT] = {
  "Thinking of you",
  "Good morning",
  "Good night",
  "See you soon",
  "Call me?",
  "Well done!",
  "Sending a hug"
};

// Status messages you can pick on the device (max 21 characters each, no accents,
// and no more than 8 of them). You can also type any text on the phone page.
const int STATUS_COUNT = 8;
const char* statusChoices[STATUS_COUNT] = {
  "Studying",
  "Working",
  "At the beach",
  "Cooking",
  "Relaxing",
  "With friends",
  "Travelling",
  "Sleeping"
};

// Hangman: the longest word that fits on the screen
const int HANG_MAX = 10;

// Address of the display, change to 0x3D if the screen stays blank
#define OLED_ADDR 0x3C

// Clocks: the city name and the time zone of each device.
// The time zone text also knows about summer time, so it changes by itself.
const char* CITY_SIDE_0 = "Amsterdam";
const char* TZ_SIDE_0   = "CET-1CEST,M3.5.0,M10.5.0/3";   // the Netherlands
const char* CITY_SIDE_1 = "Bonaire";
const char* TZ_SIDE_1   = "AST4";                          // Bonaire, no summer time

// ===========================================================================
// PINS AND DEVICE IDENTITY
// ===========================================================================
const int BTN_A = D5;
const int BTN_B = D6;
const int LED_PIN = D0;

#if DEVICE_SIDE == 0
  const char MY_SIDE = 'a';
  const char OTHER_SIDE = 'b';
  const char* MY_NAME = NAME_SIDE_0;
  const char* OTHER_NAME = NAME_SIDE_1;
  const char* MY_CITY = CITY_SIDE_0;
  const char* MY_TZ = TZ_SIDE_0;
  const char* OTHER_CITY = CITY_SIDE_1;
  const char* OTHER_TZ = TZ_SIDE_1;
#else
  const char MY_SIDE = 'b';
  const char OTHER_SIDE = 'a';
  const char* MY_NAME = NAME_SIDE_1;
  const char* OTHER_NAME = NAME_SIDE_0;
  const char* MY_CITY = CITY_SIDE_1;
  const char* MY_TZ = TZ_SIDE_1;
  const char* OTHER_CITY = CITY_SIDE_0;
  const char* OTHER_TZ = TZ_SIDE_0;
#endif

Adafruit_SSD1306 display(128, 64, &Wire, -1);

// ===========================================================================
// SCREENS AND BUTTON STATE
// ===========================================================================
const int SCR_MENU     = 0;
const int SCR_DRAW     = 1;
const int SCR_GAMELIST = 2;
const int SCR_DINO     = 3;
const int SCR_SNAKE    = 4;
const int SCR_SCORES   = 5;
const int SCR_MSGMENU  = 6;
const int SCR_PRESETS  = 7;
const int SCR_INBOX    = 8;
const int SCR_VIEWDRAW = 9;
const int SCR_WIFI     = 10;
const int SCR_EYES     = 11;
const int SCR_FEELMENU = 12;     // the list where you choose a feeling to send
const int SCR_FEELPLAY = 13;     // a feeling animation from the other device
const int SCR_CLOCKS   = 14;     // the two clocks
const int SCR_TTT      = 15;     // tic-tac-toe
const int SCR_FLAPPY   = 16;     // flappy bird
const int SCR_HANG     = 17;     // hangman
const int SCR_CANVAS   = 18;     // the shared canvas
const int SCR_PSTATUS  = 19;     // the other person's status (and a way to set mine)
const int SCR_STATUSMENU = 20;   // the list where you choose my status

int screen = SCR_MENU;
int returnScreen = SCR_MENU;     // where to go after looking at a drawing

int menuSel = 0;
int gameSel = 0;
int msgSel = 0;
int presetSel = 0;
int inboxPos = 0;
int wifiSel = 0;
int pstatusSel = 0;              // choice on the status screen
int statusSel = 0;               // highlighted item in the "my status" list
bool wifiConfirm = false;
unsigned long wifiConfirmAt = 0;

bool aWasDown = false;
bool bWasDown = false;
bool btnADown = false;            // A is held right now (used by Hangman to scroll fast)

// Hold A + B to pause a game
unsigned long bothHeldSince = 0;
const unsigned long HOLD_MS = 500;

// Text used by the list menus
char labels[12][24];

// ===========================================================================
// SAVED DATA (stays in the chip when the power is off)
// ===========================================================================
struct SaveData {
  uint16_t magic;
  int16_t myDino;          // my best scores
  int16_t mySnake;
  int16_t seenDino;        // the other person's best that I have already looked at
  int16_t seenSnake;
  uint8_t setupRequested;  // 1 = open the Wi-Fi setup page at the next start
  int16_t myFlappy;        // added later, at the end, so older saves still work
  int16_t seenFlappy;
};

const uint16_t SAVE_MAGIC = 0xA11D;
SaveData save;

void saveWrite() {
  EEPROM.put(0, save);
  EEPROM.commit();
}

void saveLoad() {
  EEPROM.begin(512);
  EEPROM.get(0, save);
  if (save.magic != SAVE_MAGIC) {
    save.magic = SAVE_MAGIC;
    save.myDino = 0;
    save.mySnake = 0;
    save.seenDino = -1;
    save.seenSnake = -1;
    save.setupRequested = 0;
    save.myFlappy = 0;
    save.seenFlappy = -1;
    saveWrite();
  }
  // A save from an older version has no Flappy scores yet: make sure they are sane
  if (save.myFlappy < 0 || save.myFlappy > 9999) {
    save.myFlappy = 0;
  }
  if (save.seenFlappy < -1 || save.seenFlappy > 9999) {
    save.seenFlappy = -1;
  }
}

// ---- Preset messages: stored in the EEPROM (after the first 64 bytes) ----
// The messages the device really uses (23 characters + the ending 0)
char presetTexts[PRESET_COUNT][24];

struct PresetStore {
  uint16_t magic;
  uint8_t count;
  char text[PRESET_COUNT][24];
};
const uint16_t PRESET_MAGIC = 0xB00B;
const int PRESET_ADDR = 64;

void presetUseDefault(int index) {
  strncpy(presetTexts[index], presetDefaults[index], 23);
  presetTexts[index][23] = '\0';
}

void presetSave() {
  PresetStore store;
  store.magic = PRESET_MAGIC;
  store.count = PRESET_COUNT;
  for (int i = 0; i < PRESET_COUNT; i++) {
    memcpy(store.text[i], presetTexts[i], 24);
  }
  EEPROM.put(PRESET_ADDR, store);
  EEPROM.commit();
}

void presetLoad() {
  PresetStore store;
  EEPROM.get(PRESET_ADDR, store);
  if (store.magic != PRESET_MAGIC || store.count != PRESET_COUNT) {
    for (int i = 0; i < PRESET_COUNT; i++) {
      presetUseDefault(i);
    }
    presetSave();
    return;
  }
  for (int i = 0; i < PRESET_COUNT; i++) {
    memcpy(presetTexts[i], store.text[i], 24);
    presetTexts[i][23] = '\0';
    if (strlen(presetTexts[i]) == 0) {
      presetUseDefault(i);
    }
  }
}

// Change one message. Only printable letters are kept, max 21 characters.
// An empty text brings back the original message.
void presetSet(int index, String value) {
  String cleaned = "";
  for (unsigned int i = 0; i < value.length() && cleaned.length() < 21; i++) {
    char c = value.charAt(i);
    if (c >= 32 && c <= 126) {
      cleaned += c;
    }
  }
  cleaned.trim();
  if (cleaned.length() == 0) {
    presetUseDefault(index);
  } else {
    cleaned.toCharArray(presetTexts[index], 24);
    presetTexts[index][23] = '\0';
  }
}

// ---- Cloud settings ----
// The values in the SETTINGS at the top are used until you save other ones on the
// phone page (Cloud tab). Saved values live in the chip and win over the code.
char cloudHost[64];
int  cloudPort = 8883;
char cloudUser[40];
char cloudPass[48];
bool cloudSavedOnChip = false;

struct CloudStore {
  uint16_t magic;
  uint16_t port;
  char host[64];
  char user[40];
  char pass[48];
};
const uint16_t CLOUD_MAGIC = 0xC10D;
const int CLOUD_ADDR = 256;       // after the preset messages (64 + 172 bytes)

// Safety checks while compiling: the saved blocks must not overlap in the EEPROM
static_assert(sizeof(SaveData) <= PRESET_ADDR, "SaveData is too big for the EEPROM space");
static_assert(PRESET_ADDR + sizeof(PresetStore) <= CLOUD_ADDR, "The preset messages overlap the cloud settings");
static_assert(CLOUD_ADDR + sizeof(CloudStore) <= 512, "The cloud settings do not fit in the EEPROM");

void cloudUseCodeValues() {
  strncpy(cloudHost, MQTT_HOST, 63);
  cloudHost[63] = '\0';
  cloudPort = MQTT_PORT;
  strncpy(cloudUser, MQTT_USER, 39);
  cloudUser[39] = '\0';
  strncpy(cloudPass, MQTT_PASS, 47);
  cloudPass[47] = '\0';
  cloudSavedOnChip = false;
}

void cloudLoad() {
  CloudStore store;
  EEPROM.get(CLOUD_ADDR, store);
  if (store.magic == CLOUD_MAGIC && store.port > 0 && store.host[0] != '\0') {
    memcpy(cloudHost, store.host, 64);
    cloudHost[63] = '\0';
    cloudPort = store.port;
    memcpy(cloudUser, store.user, 40);
    cloudUser[39] = '\0';
    memcpy(cloudPass, store.pass, 48);
    cloudPass[47] = '\0';
    cloudSavedOnChip = true;
    return;
  }
  cloudUseCodeValues();
}

void cloudSave(const char* host, int port, const char* user, const char* pass) {
  CloudStore store;
  memset(&store, 0, sizeof(store));
  store.magic = CLOUD_MAGIC;
  store.port = port;
  strncpy(store.host, host, 63);
  strncpy(store.user, user, 39);
  strncpy(store.pass, pass, 47);
  EEPROM.put(CLOUD_ADDR, store);
  EEPROM.commit();
}

// Forget the saved values, so the ones in the code are used again
void cloudForget() {
  CloudStore store;
  memset(&store, 0, sizeof(store));
  EEPROM.put(CLOUD_ADDR, store);
  EEPROM.commit();
}

// ===========================================================================
// SMALL HELPERS: toast, showing a frame
// ===========================================================================
char toastText[24] = "";
unsigned long toastUntil = 0;

void showToast(const char* text, unsigned long ms) {
  strncpy(toastText, text, 23);
  toastText[23] = '\0';
  toastUntil = millis() + ms;
}

bool toastActive() {
  return ((long)(toastUntil - millis()) > 0);
}

// Send the finished frame to the screen. A toast is a small box at the bottom.
void present(bool allowToast) {
  if (allowToast && toastActive()) {
    display.fillRect(0, 50, 128, 14, SSD1306_BLACK);
    display.drawRect(0, 50, 128, 14, SSD1306_WHITE);
    display.setCursor(4, 54);
    display.print(toastText);
  }
  display.display();
}

int nextSel(int sel, int count) {
  sel = sel + 1;
  if (sel >= count) {
    sel = 0;
  }
  return sel;
}

// ===========================================================================
// INBOX (messages and lights that arrived)
// ===========================================================================
const int KIND_TEXT = 0;
const int KIND_PING = 1;
const int INBOX_MAX = 8;

struct InboxItem {
  uint8_t kind;
  char text[24];
};

InboxItem inbox[INBOX_MAX];
int inboxCount = 0;

bool hasDrawing = false;          // an unread drawing is waiting
bool haveAnyDrawing = false;      // there is a drawing in the buffer
uint8_t receivedDraw[1024];

unsigned long ledOnUntil = 0;
unsigned long ledBlinkStart = 0;   // 0 = no double blink running

// Start two quick blinks (used when a message, drawing or score arrives)
void ledNotify() {
  ledBlinkStart = millis();
  if (ledBlinkStart == 0) {
    ledBlinkStart = 1;
  }
}

// Feelings you can send (the number travels through the cloud)
const int FEEL_HEARTBEAT = 1;
const int FEEL_HUG       = 2;
const int FEEL_KISS      = 3;
const int FEEL_HAPPY     = 4;
const int FEEL_SAD       = 5;
const int FEEL_SLEEPY    = 6;

// Feelings that arrived and wait to be shown, oldest first (a list, so none gets lost)
const int FEEL_QUEUE_SIZE = 8;
int feelQueue[FEEL_QUEUE_SIZE];
int feelQueueCount = 0;
unsigned long feelingGapUntil = 0;  // short pause between two feelings
unsigned long moodStart = 0;        // when the current mood face appeared
const unsigned long MOOD_MIN_MS = 6000;   // a mood face stays at least this long if more are waiting
int playingFeeling = 0;            // the animation that is playing now
unsigned long feelingStart = 0;
int moodType = 0;                  // the mood face the eyes show
unsigned long moodUntil = 0;
bool heartbeatLedOn = false;       // the LED follows the heartbeat animation
int feelSel = 0;                   // highlighted item in the feelings list

// A feeling arrived: blink twice, and show it as soon as the eyes are on screen
void feelingArrived(int code) {
  ledNotify();

  // add to the end of the list; if the list is full, the oldest one is dropped
  if (feelQueueCount >= FEEL_QUEUE_SIZE) {
    for (int i = 1; i < FEEL_QUEUE_SIZE; i++) {
      feelQueue[i - 1] = feelQueue[i];
    }
    feelQueueCount = FEEL_QUEUE_SIZE - 1;
  }
  feelQueue[feelQueueCount] = code;
  feelQueueCount = feelQueueCount + 1;

  bool showsSoon = (screen == SCR_EYES || screen == SCR_MENU || screen == SCR_MSGMENU ||
                    screen == SCR_FEELMENU || screen == SCR_GAMELIST || screen == SCR_CLOCKS);
  if (!showsSoon) {
    char text[24];
    snprintf(text, sizeof(text), "Feeling: %s", OTHER_NAME);
    showToast(text, 4000);
  }
}

int partnerDino = -1;             // the other person's best scores (-1 = unknown)
int partnerSnake = -1;
int partnerFlappy = -1;
bool scoreNews = false;           // their score changed since I last looked
bool partnerOnline = false;

void inboxAdd(int kind, const char* text) {
  if (inboxCount >= INBOX_MAX) {
    for (int i = 0; i < INBOX_MAX - 1; i++) {
      inbox[i] = inbox[i + 1];
    }
    inboxCount = INBOX_MAX - 1;
  }
  inbox[inboxCount].kind = kind;
  strncpy(inbox[inboxCount].text, text, 23);
  inbox[inboxCount].text[23] = '\0';
  inboxCount = inboxCount + 1;
}

void inboxRemoveAt(int index) {
  for (int i = index; i < inboxCount - 1; i++) {
    inbox[i] = inbox[i + 1];
  }
  inboxCount = inboxCount - 1;
}

// Everything unread: the drawing (if any) plus the messages
int inboxTotal() {
  int total = inboxCount;
  if (hasDrawing) {
    total = total + 1;
  }
  return total;
}

bool inboxIsDrawing(int pos) {
  return (hasDrawing && pos == 0);
}

int inboxMessageIndex(int pos) {
  if (hasDrawing) {
    return pos - 1;
  }
  return pos;
}

// ===========================================================================
// CLOUD (MQTT): topics, connecting, receiving, sending
// ===========================================================================
BearSSL::WiFiClientSecure net;       // encrypted connection (port 8883)
MQTTClient mqtt(1200);

char tOutPing[80];
char tOutText[80];
char tOutDraw[80];
char tOutFeel[80];
char tOutScoreDino[80];
char tOutScoreSnake[80];
char tOutOnline[80];
char tInAll[80];
char tInPing[80];
char tInText[80];
char tInDraw[80];
char tInFeel[80];
char tInScoreAll[80];
char tInScoreDino[80];
char tInScoreSnake[80];
char tInOnline[80];
char clientId[40];

unsigned long lastMqttTry = 0;
const unsigned long MQTT_RETRY_FAST_MS = 4000;     // first minute after start: try every 4 seconds
const unsigned long MQTT_FAST_PHASE_MS = 60000;
const unsigned long MQTT_RETRY_MS = 15000;         // after that: every 15 seconds
int lastCloudError = 0;                            // 0 = no error (shown on the Wi-Fi screen)

void buildTopics() {
  snprintf(tOutPing,       sizeof(tOutPing),       "%s/to/%c/ping",     PAIR_ID, OTHER_SIDE);
  snprintf(tOutText,       sizeof(tOutText),       "%s/to/%c/text",     PAIR_ID, OTHER_SIDE);
  snprintf(tOutDraw,       sizeof(tOutDraw),       "%s/to/%c/draw",     PAIR_ID, OTHER_SIDE);
  snprintf(tOutFeel,       sizeof(tOutFeel),       "%s/to/%c/feel",     PAIR_ID, OTHER_SIDE);
  snprintf(tOutScoreDino,  sizeof(tOutScoreDino),  "%s/score/%c/dino",  PAIR_ID, MY_SIDE);
  snprintf(tOutScoreSnake, sizeof(tOutScoreSnake), "%s/score/%c/snake", PAIR_ID, MY_SIDE);
  snprintf(tOutOnline,     sizeof(tOutOnline),     "%s/online/%c",      PAIR_ID, MY_SIDE);

  snprintf(tInAll,         sizeof(tInAll),         "%s/to/%c/#",        PAIR_ID, MY_SIDE);
  snprintf(tInPing,        sizeof(tInPing),        "%s/to/%c/ping",     PAIR_ID, MY_SIDE);
  snprintf(tInText,        sizeof(tInText),        "%s/to/%c/text",     PAIR_ID, MY_SIDE);
  snprintf(tInDraw,        sizeof(tInDraw),        "%s/to/%c/draw",     PAIR_ID, MY_SIDE);
  snprintf(tInFeel,        sizeof(tInFeel),        "%s/to/%c/feel",     PAIR_ID, MY_SIDE);
  snprintf(tInScoreAll,    sizeof(tInScoreAll),    "%s/score/%c/#",     PAIR_ID, OTHER_SIDE);
  snprintf(tInScoreDino,   sizeof(tInScoreDino),   "%s/score/%c/dino",  PAIR_ID, OTHER_SIDE);
  snprintf(tInScoreSnake,  sizeof(tInScoreSnake),  "%s/score/%c/snake", PAIR_ID, OTHER_SIDE);
  snprintf(tInOnline,      sizeof(tInOnline),      "%s/online/%c",      PAIR_ID, OTHER_SIDE);

  snprintf(clientId, sizeof(clientId), "device-%c", MY_SIDE);
}

// ---- Topic names for the newer features are built when they are needed ----
void topicTo(char* out, char side, const char* name) {
  snprintf(out, 80, "%s/to/%c/%s", PAIR_ID, side, name);
}

void topicOf(char* out, const char* what, char side) {
  snprintf(out, 80, "%s/%s/%c", PAIR_ID, what, side);
}

void topicScore(char* out, char side, const char* game) {
  snprintf(out, 80, "%s/score/%c/%s", PAIR_ID, side, game);
}

bool isTopicTo(const char* topic, char side, const char* name) {
  char t[80];
  topicTo(t, side, name);
  return (strcmp(topic, t) == 0);
}

bool isTopicOf(const char* topic, const char* what, char side) {
  char t[80];
  topicOf(t, what, side);
  return (strcmp(topic, t) == 0);
}

bool isTopicScore(const char* topic, char side, const char* game) {
  char t[80];
  topicScore(t, side, game);
  return (strcmp(topic, t) == 0);
}

bool isTopicTtt(const char* topic) {
  char t[80];
  snprintf(t, 80, "%s/ttt", PAIR_ID);
  return (strcmp(topic, t) == 0);
}

// These are written further down (they need things that are declared later)
void statusReceive(const char* bytes, int length, bool fromMe);
void tttReceive(const char* bytes, int length);
void hangReceiveWord(const char* bytes, int length);
void hangReceiveResult(const char* bytes, int length);
void canvasReceiveLive(const char* bytes, int length);
void canvasReceiveSnapshot(const char* bytes, int length, bool isMine);

int parseNumber(const char* bytes, int length) {
  char buf[12];
  int n = length;
  if (n > 11) {
    n = 11;
  }
  memcpy(buf, bytes, n);
  buf[n] = '\0';
  return atoi(buf);
}

// Called by the MQTT library for every message that arrives
void onMqttMessage(MQTTClient* client, char topic[], char bytes[], int length) {
  char text[24];

  if (strcmp(topic, tInPing) == 0) {
    inboxAdd(KIND_PING, "");
    ledOnUntil = millis() + 20000;            // light up for 20 seconds
    snprintf(text, sizeof(text), "%s thinks of you", OTHER_NAME);
    showToast(text, 4000);

  } else if (strcmp(topic, tInText) == 0) {
    int n = length;
    if (n > 23) {
      n = 23;
    }
    memcpy(text, bytes, n);
    text[n] = '\0';
    inboxAdd(KIND_TEXT, text);
    showToast("New message", 4000);
    ledNotify();

  } else if (strcmp(topic, tInDraw) == 0) {
    if (length == 1024) {
      memcpy(receivedDraw, bytes, 1024);
      hasDrawing = true;
      haveAnyDrawing = true;
      showToast("New drawing", 4000);
      ledNotify();
    }

  } else if (strcmp(topic, tInFeel) == 0) {
    if (length >= 1) {
      int code = bytes[0] - '0';
      if (code >= 1 && code <= 6) {
        feelingArrived(code);
      }
    }

  } else if (strcmp(topic, tInScoreDino) == 0) {
    partnerDino = parseNumber(bytes, length);
    if (partnerDino != save.seenDino) {
      scoreNews = true;
      showToast("New score", 4000);
      ledNotify();
    }

  } else if (strcmp(topic, tInScoreSnake) == 0) {
    partnerSnake = parseNumber(bytes, length);
    if (partnerSnake != save.seenSnake) {
      scoreNews = true;
      showToast("New score", 4000);
      ledNotify();
    }

  } else if (strcmp(topic, tInOnline) == 0) {
    partnerOnline = (length > 0 && bytes[0] == '1');

  } else if (isTopicScore(topic, OTHER_SIDE, "flappy")) {
    partnerFlappy = parseNumber(bytes, length);
    if (partnerFlappy != save.seenFlappy) {
      scoreNews = true;
      showToast("New score", 4000);
      ledNotify();
    }

  } else if (isTopicOf(topic, "status", OTHER_SIDE)) {
    statusReceive(bytes, length, false);

  } else if (isTopicOf(topic, "status", MY_SIDE)) {
    statusReceive(bytes, length, true);

  } else if (isTopicTtt(topic)) {
    tttReceive(bytes, length);

  } else if (isTopicTo(topic, MY_SIDE, "word")) {
    hangReceiveWord(bytes, length);

  } else if (isTopicTo(topic, MY_SIDE, "hangres")) {
    hangReceiveResult(bytes, length);

  } else if (isTopicTo(topic, MY_SIDE, "canvas")) {
    canvasReceiveLive(bytes, length);

  } else if (isTopicOf(topic, "canvas/snap", OTHER_SIDE)) {
    canvasReceiveSnapshot(bytes, length, false);

  } else if (isTopicOf(topic, "canvas/snap", MY_SIDE)) {
    canvasReceiveSnapshot(bytes, length, true);
  }
}

void publishScore(const char* topic, int value) {
  if (!mqtt.connected()) {
    return;
  }
  char buf[12];
  snprintf(buf, sizeof(buf), "%d", value);
  mqtt.publish(topic, buf, true, 1);          // retained: the newest score stays in the cloud
}

// ---- Memory for the encrypted connection ----
// The encrypted connection needs a lot of memory. Most of it is the "receive buffer".
// It can be small when the broker supports that, so we start small and only take a
// bigger buffer when the connection fails.
int tlsRxSize = 0;                  // 0 = not decided yet

void tlsPrepare() {
  net.stop();                       // free what an earlier attempt left behind
  if (tlsRxSize == 0) {
    if (net.probeMaxFragmentLength(cloudHost, cloudPort, 512)) {
      tlsRxSize = 512;              // the broker can send small pieces: needs the least memory
    } else {
      tlsRxSize = 4096;
    }
  }
  net.setBufferSizes(tlsRxSize, 512);
}

void tlsNextSize() {
  if (tlsRxSize < 4096) {
    tlsRxSize = 4096;
  } else if (tlsRxSize < 8192) {
    tlsRxSize = 8192;
  } else if (tlsRxSize < 16384) {
    tlsRxSize = 16384;
  } else {
    tlsRxSize = 512;
  }
}

bool mqttTryConnect() {
  lastMqttTry = millis();
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }


  tlsPrepare();
  mqtt.setWill(tOutOnline, "0", true, 1);
  bool ok = mqtt.connect(clientId, cloudUser, cloudPass);
  // mqtt.setWill(tOutOnline, "0", true, 1);
  // bool ok = mqtt.connect(clientId, cloudUser, cloudPass);
  if (!ok) {
    lastCloudError = (int)mqtt.lastError();
    char sslText[64];
    sslText[0] = '\0';
    int sslError = net.getLastSSLError(sslText, sizeof(sslText));
    Serial.print("Cloud connect failed, error ");
    Serial.print(lastCloudError);
    Serial.print(", free memory ");
    Serial.print(ESP.getFreeHeap());
    Serial.print(", receive buffer ");
    Serial.print(tlsRxSize);
    Serial.print(", SSL error ");
    Serial.print(sslError);
    Serial.print(" ");
    Serial.println(sslText);
    if (lastCloudError == -3) {
      tlsNextSize();                // could not connect: next time try another buffer size
    }
    net.stop();                     // give the memory back
    return false;
  }
  lastCloudError = 0;

  mqtt.subscribe(tInAll, 1);
  mqtt.subscribe(tInScoreAll, 1);
  mqtt.subscribe(tInOnline, 1);
  mqtt.publish(tOutOnline, "1", true, 1);

  // Status messages, tic-tac-toe and the shared canvas
  char t[80];
  topicOf(t, "status", OTHER_SIDE);
  mqtt.subscribe(t, 1);
  topicOf(t, "status", MY_SIDE);
  mqtt.subscribe(t, 1);
  snprintf(t, sizeof(t), "%s/ttt", PAIR_ID);
  mqtt.subscribe(t, 1);
  topicOf(t, "canvas/snap", OTHER_SIDE);
  mqtt.subscribe(t, 1);
  topicOf(t, "canvas/snap", MY_SIDE);
  mqtt.subscribe(t, 1);

  // Share my best scores (in case I beat them while offline)
  if (save.myDino > 0) {
    publishScore(tOutScoreDino, save.myDino);
  }
  if (save.mySnake > 0) {
    publishScore(tOutScoreSnake, save.mySnake);
  }
  if (save.myFlappy > 0) {
    topicScore(t, MY_SIDE, "flappy");
    publishScore(t, save.myFlappy);
  }
  return true;
}

bool sendDrawing() {
  if (!mqtt.connected()) {
    return false;
  }
  return mqtt.publish(tOutDraw, (const char*)display.getBuffer(), 1024, false, 1);
}

bool sendPing() {
  if (!mqtt.connected()) {
    return false;
  }
  return mqtt.publish(tOutPing, "1", false, 1);
}

bool sendText(const char* text) {
  if (!mqtt.connected()) {
    return false;
  }
  return mqtt.publish(tOutText, text, false, 1);
}

bool sendFeeling(int code) {
  if (!mqtt.connected()) {
    return false;
  }
  char buf[2];
  buf[0] = '0' + code;
  buf[1] = '\0';
  return mqtt.publish(tOutFeel, buf, false, 1);
}

// ===========================================================================
// STATUS MESSAGES, TIC-TAC-TOE AND HANGMAN (the part that talks to the cloud)
// ===========================================================================

// ---- Status message ("Studying", "At the beach"...) ----
char myStatus[24] = "";
char partnerStatus[24] = "";
bool partnerStatusKnown = false;     // the first status after start-up does not pop up

// Copies a status text (printable letters only, max 21). The text "-" means "nothing".
void statusCopy(char* dest, const char* bytes, int length) {
  int pos = 0;
  for (int i = 0; i < length && pos < 21; i++) {
    char c = bytes[i];
    if (c >= 32 && c <= 126) {
      dest[pos] = c;
      pos = pos + 1;
    }
  }
  dest[pos] = '\0';
  if (strcmp(dest, "-") == 0) {
    dest[0] = '\0';
  }
}

void statusReceive(const char* bytes, int length, bool fromMe) {
  if (fromMe) {
    statusCopy(myStatus, bytes, length);      // the cloud remembers my status after a restart
    return;
  }
  char fresh[24];
  statusCopy(fresh, bytes, length);
  bool changed = (strcmp(fresh, partnerStatus) != 0);
  strcpy(partnerStatus, fresh);
  if (changed && partnerStatusKnown && fresh[0] != '\0') {
    char text[24];
    snprintf(text, 22, "%s: %s", OTHER_NAME, fresh);
    showToast(text, 4000);
  }
  partnerStatusKnown = true;
}

// An empty text clears the status. It is kept (retained) in the cloud.
bool sendStatus(const char* text) {
  if (!mqtt.connected()) {
    return false;
  }
  char t[80];
  topicOf(t, "status", MY_SIDE);
  bool ok;
  if (strlen(text) == 0) {
    ok = mqtt.publish(t, "-", true, 1);
  } else {
    ok = mqtt.publish(t, text, true, 1);
  }
  if (ok) {
    strncpy(myStatus, text, 23);
    myStatus[23] = '\0';
  }
  return ok;
}

// ---- Tic-tac-toe ----
// The whole game is one short text that the cloud keeps for you: "seq,board,turn,result"
//   seq    = counts up with every move (the newest one wins)
//   board  = 9 characters: . (empty) X O
//   turn   = a or b: whose turn it is
//   result = . (playing), a or b (that device won), d (draw)
// Device a plays X, device b plays O.
char tttBoard[10] = ".........";
int  tttSeq = 0;
char tttTurn = 'a';
char tttResult = '.';
int  tttCursor = 0;               // 0 to 8 = a square, 9 = the Exit choice

char tttSymbol(char side) {
  if (side == 'a') {
    return 'X';
  }
  return 'O';
}

// Looks at a board. Returns 'X' or 'O' if that symbol has three in a row,
// 'd' if the board is full, '.' if the game goes on.
char tttCheck(const char* b) {
  static const int lines[8][3] = {
    {0, 1, 2}, {3, 4, 5}, {6, 7, 8},
    {0, 3, 6}, {1, 4, 7}, {2, 5, 8},
    {0, 4, 8}, {2, 4, 6}
  };
  for (int i = 0; i < 8; i++) {
    char first = b[lines[i][0]];
    if (first != '.' && first == b[lines[i][1]] && first == b[lines[i][2]]) {
      return first;
    }
  }
  for (int i = 0; i < 9; i++) {
    if (b[i] == '.') {
      return '.';
    }
  }
  return 'd';
}

bool tttMyTurn() {
  return (tttResult == '.' && tttTurn == MY_SIDE);
}

int tttFirstCursor() {
  for (int i = 0; i < 9; i++) {
    if (tttBoard[i] == '.') {
      return i;
    }
  }
  return 9;
}

bool tttPublishState(int seq, const char* board, char turn, char result) {
  if (!mqtt.connected()) {
    return false;
  }
  char t[80];
  snprintf(t, sizeof(t), "%s/ttt", PAIR_ID);
  char msg[28];
  snprintf(msg, sizeof(msg), "%d,%s,%c,%c", seq, board, turn, result);
  return mqtt.publish(t, msg, true, 1);
}

// A new state arrived from the cloud (also my own, which is ignored: same number)
void tttReceive(const char* bytes, int length) {
  if (length < 15 || length > 24) {
    return;
  }
  char buf[28];
  memcpy(buf, bytes, length);
  buf[length] = '\0';

  int comma = 0;
  while (buf[comma] != ',' && buf[comma] != '\0') {
    comma = comma + 1;
  }
  if (buf[comma] != ',') {
    return;
  }
  int p = comma + 1;                       // where the board starts
  if (length != p + 13 || buf[p + 9] != ',' || buf[p + 11] != ',') {
    return;
  }
  for (int i = 0; i < 9; i++) {
    char c = buf[p + i];
    if (c != '.' && c != 'X' && c != 'O') {
      return;
    }
  }
  int seq = atoi(buf);
  char turn = buf[p + 10];
  char result = buf[p + 12];
  if (seq <= tttSeq) {
    return;                                // my own message coming back, or an old one
  }

  memcpy(tttBoard, buf + p, 9);
  tttBoard[9] = '\0';
  tttSeq = seq;
  tttTurn = turn;
  tttResult = result;

  if (screen != SCR_TTT) {
    if (result == '.' && turn == MY_SIDE) {
      char text[24];
      snprintf(text, sizeof(text), "Your turn! (%c)", tttSymbol(MY_SIDE));
      showToast(text, 4000);
      ledNotify();
    } else if (result != '.') {
      showToast("Tic-tac-toe finished", 4000);
      ledNotify();
    }
  }
}

// I put my mark on a square. Returns false if that was not possible.
bool tttPlace(int cell) {
  if (!tttMyTurn() || cell < 0 || cell > 8 || tttBoard[cell] != '.') {
    return false;
  }
  char nb[10];
  memcpy(nb, tttBoard, 10);
  nb[cell] = tttSymbol(MY_SIDE);

  char found = tttCheck(nb);
  char result = '.';
  if (found == 'd') {
    result = 'd';
  } else if (found != '.') {
    result = MY_SIDE;                      // I made three in a row
  }
  if (!tttPublishState(tttSeq + 1, nb, OTHER_SIDE, result)) {
    return false;
  }
  memcpy(tttBoard, nb, 10);
  tttSeq = tttSeq + 1;
  tttTurn = OTHER_SIDE;
  tttResult = result;
  return true;
}

// A new game: the one who starts changes every game
bool tttNewGame() {
  int seq = tttSeq + 1;
  char turn = 'a';
  if (seq % 2 != 0) {
    turn = 'b';
  }
  if (!tttPublishState(seq, ".........", turn, '.')) {
    return false;
  }
  strcpy(tttBoard, ".........");
  tttSeq = seq;
  tttTurn = turn;
  tttResult = '.';
  tttCursor = 0;
  return true;
}

// ---- Hangman ----
// The other person types a word on their phone page. It arrives here,
// and you guess the letters on the device (6 wrong guesses and you lose).
char hangWord[HANG_MAX + 1] = "";
bool hangHave = false;               // there is a word to guess
bool hangGuessed[26];
int  hangWrong = 0;
int  hangSel = 0;                    // 0 to 25 = a letter, 26 = the Exit choice
int  hangState = 0;                  // 0 = playing, 1 = won, 2 = lost
const int HANG_MAX_WRONG = 6;

void hangNewRound() {
  for (int i = 0; i < 26; i++) {
    hangGuessed[i] = false;
  }
  hangWrong = 0;
  hangSel = 0;
  hangState = 0;
}

void hangReceiveWord(const char* bytes, int length) {
  char word[HANG_MAX + 1];
  int n = 0;
  for (int i = 0; i < length && n < HANG_MAX; i++) {
    char c = bytes[i];
    if (c >= 'a' && c <= 'z') {
      c = c - 'a' + 'A';
    }
    if (c >= 'A' && c <= 'Z') {
      word[n] = c;
      n = n + 1;
    }
  }
  word[n] = '\0';
  if (n < 2) {
    return;
  }
  strcpy(hangWord, word);
  hangHave = true;
  hangNewRound();
  showToast("New hangman word", 4000);
  ledNotify();
}

void hangReceiveResult(const char* bytes, int length) {
  if (length < 1) {
    return;
  }
  char text[24];
  if (bytes[0] == 'W') {
    snprintf(text, 22, "%s solved it!", OTHER_NAME);
  } else {
    snprintf(text, 22, "%s: out of tries", OTHER_NAME);
  }
  showToast(text, 4000);
  ledNotify();
}

// Used by the phone page: send a word to the other device
bool hangSendWord(const char* word) {
  if (!mqtt.connected()) {
    return false;
  }
  char t[80];
  topicTo(t, OTHER_SIDE, "word");
  return mqtt.publish(t, word, false, 1);
}

void hangSendResult(bool won) {
  if (!mqtt.connected()) {
    return;
  }
  char t[80];
  topicTo(t, OTHER_SIDE, "hangres");
  if (won) {
    mqtt.publish(t, "W", false, 1);
  } else {
    mqtt.publish(t, "L", false, 1);
  }
}

bool hangWordHas(char letter) {
  for (int i = 0; hangWord[i] != '\0'; i++) {
    if (hangWord[i] == letter) {
      return true;
    }
  }
  return false;
}

void hangGuess(int index) {
  if (hangState != 0 || index < 0 || index > 25 || hangGuessed[index]) {
    return;
  }
  hangGuessed[index] = true;
  char letter = 'A' + index;
  if (hangWordHas(letter)) {
    bool all = true;
    for (int i = 0; hangWord[i] != '\0'; i++) {
      if (!hangGuessed[hangWord[i] - 'A']) {
        all = false;
      }
    }
    if (all) {
      hangState = 1;
      hangSendResult(true);
    }
  } else {
    hangWrong = hangWrong + 1;
    if (hangWrong >= HANG_MAX_WRONG) {
      hangState = 2;
      hangSendResult(false);
    }
  }
}

// Move to the next letter that was not guessed yet (after Z comes Exit, then A again)
void hangNextLetter() {
  for (int step = 0; step < 27; step++) {
    hangSel = hangSel + 1;
    if (hangSel > 26) {
      hangSel = 0;
    }
    if (hangSel == 26 || !hangGuessed[hangSel]) {
      return;
    }
  }
}

// ===========================================================================
// DRAW PAD (web page on the device + live connection to the phone)
// ===========================================================================
unsigned long lastActivity = 0;           // last time a button was pressed
ESP8266WebServer padServer(80);
WebSocketsServer padSocket(81);
bool padStarted = false;
bool padDirty = false;
bool padFresh = true;             // nothing drawn yet (the screen shows instructions)
unsigned long lastRender = 0;

void padTouch() {
  if (padFresh) {
    display.clearDisplay();
    padFresh = false;
  }
}

void padDrawThickLine(int x0, int y0, int x1, int y1, int size) {
  padTouch();
  x0 = constrain(x0, 0, 127);
  x1 = constrain(x1, 0, 127);
  y0 = constrain(y0, 0, 63);
  y1 = constrain(y1, 0, 63);

  if (size <= 1) {
    display.drawLine(x0, y0, x1, y1, SSD1306_WHITE);
    padDirty = true;
    return;
  }

  int r = size / 2;
  int dx = abs(x1 - x0);
  int sx = (x0 < x1) ? 1 : -1;
  int dy = -abs(y1 - y0);
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx + dy;
  int e2;

  while (true) {
    display.fillCircle(x0, y0, r, SSD1306_WHITE);
    if (x0 == x1 && y0 == y1) {
      break;
    }
    e2 = 2 * err;
    if (e2 >= dy) {
      err = err + dy;
      x0 = x0 + sx;
    }
    if (e2 <= dx) {
      err = err + dx;
      y0 = y0 + sy;
    }
  }
  padDirty = true;
}

void padDrawDot(int x, int y, int size) {
  padTouch();
  x = constrain(x, 0, 127);
  y = constrain(y, 0, 63);
  int r = size / 2;
  if (r < 0) {
    r = 0;
  }
  display.fillCircle(x, y, r, SSD1306_WHITE);
  padDirty = true;
}

void padClear() {
  padFresh = false;
  display.clearDisplay();
  padDirty = true;
}

// Send what is on the screen to the other device
void padSend() {
  if (padFresh) {
    if (padStarted) {
      padSocket.broadcastTXT("EMPTY");
    }
    return;
  }
  if (sendDrawing()) {
    ledOnUntil = millis() + 300;
    if (padStarted) {
      padSocket.broadcastTXT("SENT");
    }
  } else {
    if (padStarted) {
      padSocket.broadcastTXT("FAIL");
    }
  }
}

void padHandleCommand(char* cmd) {
  char* type = strtok(cmd, ",");
  if (!type) {
    return;
  }

  if (strcmp(type, "CLR") == 0) {
    padClear();
  } else if (strcmp(type, "SEND") == 0) {
    padSend();
  } else if (strcmp(type, "L") == 0) {
    char* a = strtok(NULL, ",");
    char* b = strtok(NULL, ",");
    char* c = strtok(NULL, ",");
    char* d = strtok(NULL, ",");
    char* e = strtok(NULL, ",");
    if (a && b && c && d && e) {
      padDrawThickLine(atoi(a), atoi(b), atoi(c), atoi(d), atoi(e));
    }
  } else if (strcmp(type, "P") == 0) {
    char* a = strtok(NULL, ",");
    char* b = strtok(NULL, ",");
    char* c = strtok(NULL, ",");
    if (a && b && c) {
      padDrawDot(atoi(a), atoi(b), atoi(c));
    }
  }
}

// The phone sends several commands in one message, separated by ;
// drawingOnly = true: only drawing commands (L, P, CLR) are accepted. That is used
// for the shared canvas, so no one can trigger "SEND" through the cloud.
void padHandleMessage(uint8_t* data, size_t len, bool drawingOnly) {
  static char buf[600];
  if (len >= sizeof(buf)) {
    len = sizeof(buf) - 1;
  }
  memcpy(buf, data, len);
  buf[len] = '\0';

  char* saveptr;
  char* token = strtok_r(buf, ";", &saveptr);
  while (token) {
    bool allowed = true;
    if (drawingOnly) {
      bool isLine = (token[0] == 'L' && token[1] == ',');
      bool isDot = (token[0] == 'P' && token[1] == ',');
      bool isClear = (strcmp(token, "CLR") == 0);
      allowed = (isLine || isDot || isClear);
    }
    if (allowed) {
      padHandleCommand(token);
    }
    token = strtok_r(NULL, ";", &saveptr);
  }
}

// ---------------------------------------------------------------------------
// SHARED CANVAS: one picture that both of you draw on
//   - while the canvas is open, every stroke from the phone is also sent live to
//     the other device (not saved, only passed on)
//   - a few seconds after you stop drawing, the whole picture is saved in the cloud
//     (as a "snapshot"), so the other device gets it even if it was off
// ---------------------------------------------------------------------------
uint8_t canvasBuf[1024];            // the picture while the canvas screen is closed
bool canvasDirty = false;           // I changed it and the cloud does not have it yet
bool canvasLoaded = false;          // the saved picture was received (or I drew)
unsigned long canvasLastStroke = 0;

bool canvasIsEmpty() {
  for (int i = 0; i < 1024; i++) {
    if (canvasBuf[i] != 0) {
      return false;
    }
  }
  return true;
}

// Save a picture in the cloud (retained: it stays there for the other device)
bool canvasTryPublish(const uint8_t* data) {
  if (!mqtt.connected()) {
    return false;
  }
  char t[80];
  topicOf(t, "canvas/snap", MY_SIDE);
  bool ok = mqtt.publish(t, (const char*)data, 1024, true, 1);
  if (ok) {
    canvasDirty = false;
  }
  return ok;
}

// Show the whole picture on the phone page
void canvasSendPicture() {
  if (padStarted && !padFresh) {
    padSocket.broadcastBIN(display.getBuffer(), 1024);
  }
}

void canvasEnter() {
  screen = SCR_CANVAS;
  memcpy(display.getBuffer(), canvasBuf, 1024);
  padDirty = false;
  if (canvasIsEmpty()) {
    // nothing drawn yet: show where to draw (the first stroke clears this text)
    padFresh = true;
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("SHARED CANVAS");
    display.setCursor(0, 14);
    display.println("Draw on your phone:");
    display.setCursor(0, 26);
    if (WiFi.status() == WL_CONNECTED) {
      String host = String(clientId) + ".local";
      display.println(host);
    } else {
      display.println("No Wi-Fi connection");
    }
    display.setCursor(0, 54);
    display.println("B = back");
  } else {
    padFresh = false;
  }
  display.display();
  if (padStarted) {
    padSocket.broadcastTXT("CANVAS,1");
    canvasSendPicture();
  }
}

void canvasLeave() {
  if (!padFresh) {
    memcpy(canvasBuf, display.getBuffer(), 1024);
  }
  if (canvasDirty) {
    canvasTryPublish(canvasBuf);
  }
}

// Strokes waiting to go to the other device. Sending every little stroke on its own
// over the secure cloud link is slow and makes my own screen lag, so they are
// collected and sent together a few times per second.
char canvasOut[560];
int canvasOutLen = 0;
unsigned long canvasOutLastSent = 0;

void canvasFlushOut() {
  if (canvasOutLen <= 0) {
    return;
  }
  if (mqtt.connected()) {
    char t[80];
    topicTo(t, OTHER_SIDE, "canvas");
    mqtt.publish(t, (const char*)canvasOut, canvasOutLen, false, 0);
  }
  canvasOutLen = 0;
  canvasOutLastSent = millis();
}

// Drawing commands from my own phone: draw them, and pass them on to the other device
void canvasLocalCommands(uint8_t* payload, size_t length) {
  if (length > 0 && length < 500) {
    if (canvasOutLen + (int)length + 1 >= (int)sizeof(canvasOut)) {
      canvasFlushOut();
    }
    if (canvasOutLen > 0) {
      canvasOut[canvasOutLen++] = ';';
    }
    memcpy(canvasOut + canvasOutLen, payload, length);
    canvasOutLen += (int)length;
  }
  padHandleMessage(payload, length, true);
  canvasDirty = true;
  canvasLoaded = true;
  canvasLastStroke = millis();
}

// Strokes from the other device (only used while my canvas is open)
void canvasReceiveLive(const char* bytes, int length) {
  if (screen != SCR_CANVAS || length <= 0 || length >= 600) {
    return;
  }
  padHandleMessage((uint8_t*)bytes, length, true);
  if (padStarted) {
    String text = "S:";
    text.concat(bytes, length);
    padSocket.broadcastTXT(text.c_str());
  }
}

// A saved picture from the cloud
void canvasReceiveSnapshot(const char* bytes, int length, bool isMine) {
  if (length != 1024) {
    return;
  }
  if (isMine && canvasLoaded) {
    return;                            // my own copy only matters right after start-up
  }
  canvasLoaded = true;
  const uint8_t* data = (const uint8_t*)bytes;

  bool onCanvas = (screen == SCR_CANVAS);
  uint8_t* target = canvasBuf;
  if (onCanvas) {
    target = display.getBuffer();
  }
  // If I am drawing right now (or have changes the cloud does not know yet),
  // the two pictures are merged, so nothing I drew is lost.
  bool busy = false;
  if (onCanvas && !padFresh) {
    busy = (canvasDirty || (millis() - canvasLastStroke < 3000));
  } else if (!onCanvas) {
    busy = canvasDirty;
  }
  if (busy) {
    for (int i = 0; i < 1024; i++) {
      target[i] = target[i] | data[i];
    }
    canvasDirty = true;
    canvasLastStroke = millis();
  } else {
    memcpy(target, data, 1024);
  }
  if (onCanvas) {
    padFresh = false;
    padDirty = true;
    canvasSendPicture();
  }
}

// Called every loop: when the canvas is closed and has unsaved changes, save them
void canvasMaintain() {
  if (screen == SCR_CANVAS) {
    return;
  }
  if (canvasDirty && mqtt.connected() && millis() - canvasLastStroke > 1500) {
    if (!canvasTryPublish(canvasBuf)) {
      canvasLastStroke = millis();
    }
  }
}

void handleCanvas(bool aJust, bool bJust) {
  if (bJust) {
    canvasFlushOut();
    canvasLeave();
    screen = SCR_MENU;
    if (padStarted) {
      padSocket.broadcastTXT("CANVAS,0");
    }
    return;
  }
  if (padDirty && (millis() - lastRender >= 20)) {
    display.display();
    padDirty = false;
    lastRender = millis();
  }
  // send the collected strokes to the other device a few times per second
  if (canvasOutLen > 0 && millis() - canvasOutLastSent >= 150) {
    canvasFlushOut();
  }
  // a short pause after the last stroke: save the picture in the cloud
  if (canvasDirty && millis() - canvasLastStroke > 1500) {
    canvasTryPublish(display.getBuffer());
    if (canvasDirty) {
      canvasLastStroke = millis();      // not possible right now (offline): try again later
    }
  }
}

// ===========================================================================
// PHONE PAGE: draw pad, messages editor, update over the air, status
// The page lives on the chip, no internet needed.
// ===========================================================================
const char INDEX_HTML[] PROGMEM = R"HTMLPAGE(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
<title>Device</title>
<style>
  :root{--bg:#0a0d10;--panel:#12171c;--border:#232b32;--accent:#6ee7d8;--pink:#ff7aa8;--warn:#ffb454;--text:#e6edf0;--dim:#7c8b94;--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;}
  *{box-sizing:border-box;-webkit-tap-highlight-color:transparent;}
  html,body{margin:0;min-height:100%;}
  body{background:var(--bg);color:var(--text);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Arial,sans-serif;display:flex;flex-direction:column;align-items:center;padding:20px 16px 32px;-webkit-user-select:none;user-select:none;}
  input{-webkit-user-select:text;user-select:text;}
  .topbar{width:100%;max-width:640px;display:flex;align-items:center;justify-content:space-between;margin-bottom:14px;font-family:var(--mono);}
  .topbar b{font-size:15px;letter-spacing:.5px;}
  .status{display:flex;align-items:center;gap:7px;font-size:11px;color:var(--dim);padding:5px 10px;border:1px solid var(--border);border-radius:20px;background:var(--panel);}
  .dot{width:7px;height:7px;border-radius:50%;background:#4a555c;}
  .status.live{color:var(--accent);}
  .status.live .dot{background:var(--accent);box-shadow:0 0 6px var(--accent);}
  .tabs{width:100%;max-width:640px;display:flex;gap:6px;margin-bottom:14px;}
  .tabs button{flex:1;padding:11px 4px;font-size:11px;color:var(--dim);}
  .tabs button.on{color:var(--accent);border-color:var(--accent);background:#0f1a1b;}
  .panel{display:none;width:100%;max-width:640px;}
  .panel.on{display:block;}
  .card{background:var(--panel);border:1px solid var(--border);border-radius:16px;padding:16px;margin-bottom:14px;}
  .screen-wrap{position:relative;border-radius:6px;background:#000;padding:12px;border:1px solid #1c2329;box-shadow:0 0 40px -12px #3a5a56;}
  canvas#pad{display:block;width:100%;height:auto;aspect-ratio:2/1;background:#000;image-rendering:pixelated;image-rendering:crisp-edges;touch-action:none;cursor:crosshair;}
  .overlay{position:absolute;left:0;top:0;right:0;bottom:0;background:rgba(10,13,16,.93);border-radius:6px;display:none;flex-direction:column;align-items:center;justify-content:center;gap:12px;padding:16px;text-align:center;font-family:var(--mono);font-size:12px;color:var(--dim);}
  .overlay.on{display:flex;}
  .overlay button{flex:none;color:var(--accent);border-color:var(--accent);}
  .note{text-align:center;font-family:var(--mono);font-size:11px;color:var(--dim);margin-top:10px;min-height:16px;}
  .row{display:flex;align-items:center;gap:14px;margin-bottom:14px;}
  .row label{font-family:var(--mono);font-size:11px;color:var(--dim);letter-spacing:1px;min-width:64px;}
  input[type=range]{flex:1;-webkit-appearance:none;height:4px;border-radius:2px;background:var(--border);outline:none;}
  input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:22px;height:22px;border-radius:50%;background:var(--accent);border:3px solid #0a0d10;box-shadow:0 0 0 1px var(--accent);cursor:pointer;}
  input[type=range]::-moz-range-thumb{width:16px;height:16px;border-radius:50%;background:var(--accent);border:3px solid #0a0d10;cursor:pointer;}
  .pensize-val{font-family:var(--mono);font-size:13px;min-width:34px;text-align:right;}
  .btnrow{display:flex;gap:10px;}
  button{flex:1;font-family:var(--mono);font-size:12px;letter-spacing:1px;text-transform:uppercase;border-radius:9px;border:1px solid var(--border);padding:14px 16px;cursor:pointer;background:transparent;color:var(--text);transition:transform .08s;}
  button:active{transform:scale(.96);}
  button:disabled{opacity:.4;}
  .btn-clear{color:var(--warn);border-color:#4a3a24;}
  .btn-send{color:var(--pink);border-color:#5a2a40;}
  .btn-ok{color:var(--accent);border-color:var(--accent);}
  h2{margin:0 0 6px;font-family:var(--mono);font-size:13px;letter-spacing:1px;}
  p.help{margin:0 0 14px;font-size:13px;line-height:1.5;color:var(--dim);}
  .field{margin-bottom:12px;}
  .field label{display:flex;justify-content:space-between;font-family:var(--mono);font-size:10px;color:var(--dim);letter-spacing:1px;margin-bottom:5px;}
  input[type=text],input[type=password]{width:100%;background:#0a0d10;border:1px solid var(--border);border-radius:9px;color:var(--text);font-family:var(--mono);font-size:16px;padding:12px;outline:none;}
  input[type=text]:focus,input[type=password]:focus{border-color:var(--accent);}
  input[type=file]{width:100%;color:var(--dim);font-size:13px;margin-bottom:12px;}
  .bar{height:8px;border-radius:4px;background:var(--border);overflow:hidden;margin:6px 0 10px;}
  .bar i{display:block;height:100%;width:0;background:var(--accent);transition:width .15s;}
  .msg{font-family:var(--mono);font-size:12px;color:var(--dim);min-height:18px;margin-top:10px;line-height:1.5;}
  .msg.good{color:var(--accent);}
  .msg.bad{color:var(--warn);}
  table{width:100%;border-collapse:collapse;font-family:var(--mono);font-size:12px;}
  td{padding:9px 0;border-bottom:1px solid var(--border);}
  td:first-child{color:var(--dim);}
  td:last-child{text-align:right;word-break:break-all;}
  tr:last-child td{border-bottom:none;}
  footer{margin-top:10px;font-family:var(--mono);font-size:10px;color:#4a555c;}
</style>
</head>
<body>
  <div class="topbar">
    <b id="title">DEVICE</b>
    <div class="status" id="status"><span class="dot"></span><span id="statusText">connecting</span></div>
  </div>

  <div class="tabs">
    <button class="on" data-tab="draw">Draw</button>
    <button data-tab="messages">Messages</button>
    <button data-tab="cloud">Cloud</button>
    <button data-tab="update">Update</button>
    <button data-tab="status">Status</button>
  </div>

  <!-- DRAW -->
  <div class="panel on" id="tab-draw">
    <div class="btnrow" style="margin-bottom:14px">
      <button id="modePad" class="btn-ok">My drawing</button>
      <button id="modeShared">Shared canvas</button>
    </div>
    <div class="card">
      <div class="screen-wrap">
        <canvas id="pad" width="128" height="64"></canvas>
        <div class="overlay" id="overlay">
          <div id="overlayText">closed on the device</div>
          <button id="openBtn">Open on device</button>
        </div>
      </div>
      <div class="note" id="note">draw here, it appears on the device</div>
    </div>
    <div class="card">
      <div class="row">
        <label>PEN SIZE</label>
        <input type="range" id="penSize" min="1" max="8" value="2" step="1">
        <div class="pensize-val" id="penVal">2px</div>
      </div>
      <div class="btnrow" style="margin-bottom:0">
        <button class="btn-clear" id="clearBtn">Clear</button>
        <button class="btn-send" id="sendBtn">Send &hearts;</button>
      </div>
    </div>
  </div>

  <!-- MESSAGES -->
  <div class="panel" id="tab-messages">
    <div class="card">
      <h2>YOUR PRESET MESSAGES</h2>
      <p class="help">These are the messages you can send from the device (Messages &gt; Send a message). Max 21 characters, no accents. Leave one empty to get the original back.</p>
      <div id="presetList"></div>
      <div class="btnrow">
        <button id="resetPresets">Defaults</button>
        <button class="btn-ok" id="savePresets">Save</button>
      </div>
      <div class="msg" id="presetMsg"></div>
    </div>
    <div class="card">
      <h2>YOUR STATUS</h2>
      <p class="help">A short text that the other device shows, like "Studying" or "At the beach". You can also pick one on the device (Messages &gt; Status).</p>
      <div class="field">
        <label><span>STATUS</span><span id="statusCount">0/21</span></label>
        <input type="text" id="statusInput" maxlength="21" autocomplete="off" autocorrect="off">
      </div>
      <div class="btnrow">
        <button id="clearStatus">Clear</button>
        <button class="btn-ok" id="setStatus">Set</button>
      </div>
      <div class="msg" id="statusMsg"></div>
    </div>
    <div class="card">
      <h2>HANGMAN WORD</h2>
      <p class="help">Type a word of 2 to 10 letters for the other person to guess. It shows up in Games &gt; Hangman on their device.</p>
      <div class="field">
        <label><span>WORD</span><span id="wordCount">0/10</span></label>
        <input type="text" id="wordInput" autocomplete="off" autocorrect="off" autocapitalize="characters">
      </div>
      <button class="btn-ok" id="sendWord" style="width:100%">Send word</button>
      <div class="msg" id="wordMsg"></div>
    </div>
  </div>

  <!-- CLOUD -->
  <div class="panel" id="tab-cloud">
    <div class="card">
      <h2>CLOUD CONNECTION</h2>
      <p class="help">The internet broker that both devices use to talk to each other. Use exactly the same settings on both devices. After saving, the device restarts. Right now: <span id="cloudNow">...</span></p>
      <div class="field">
        <label><span>ADDRESS (no https://)</span></label>
        <input type="text" id="cloudHost" autocomplete="off" autocapitalize="off" autocorrect="off">
      </div>
      <div class="field">
        <label><span>PORT (8883)</span></label>
        <input type="text" id="cloudPort" inputmode="numeric" autocomplete="off">
      </div>
      <div class="field">
        <label><span>USERNAME</span></label>
        <input type="text" id="cloudUser" autocomplete="off" autocapitalize="off" autocorrect="off">
      </div>
      <div class="field">
        <label><span>PASSWORD</span></label>
        <input type="password" id="cloudPass" autocomplete="off">
      </div>
      <div class="field">
        <label><span>UPDATE PIN</span></label>
        <input type="password" id="cloudPin" autocomplete="off" autocapitalize="off">
      </div>
      <div class="btnrow">
        <button id="resetCloud">Use code values</button>
        <button class="btn-ok" id="saveCloud">Save</button>
      </div>
      <div class="msg" id="cloudMsg"></div>
    </div>
  </div>

  <!-- UPDATE -->
  <div class="panel" id="tab-update">
    <div class="card">
      <h2>UPDATE THE DEVICE</h2>
      <p class="help">In the Arduino IDE choose <b>Sketch &gt; Export Compiled Binary</b>, then pick the .bin file here. Your phone or computer must be on the same Wi-Fi as this device. Running: <span id="curVersion">...</span></p>
      <div class="field">
        <label><span>UPDATE PIN</span></label>
        <input type="password" id="otaPin" autocomplete="off" autocapitalize="off">
      </div>
      <input type="file" id="otaFile" accept=".bin">
      <div class="bar"><i id="otaBar"></i></div>
      <button class="btn-ok" id="otaBtn" style="width:100%">Upload and install</button>
      <div class="msg" id="otaMsg"></div>
    </div>
  </div>

  <!-- STATUS -->
  <div class="panel" id="tab-status">
    <div class="card">
      <h2>STATUS</h2>
      <table id="statusTable"></table>
      <div class="btnrow" style="margin-top:14px">
        <button id="refreshBtn">Refresh</button>
      </div>
    </div>
  </div>

  <footer>draw pad based on OLED Draw Pad by Tech By Nandhu</footer>

<script>
(function(){
  function $(id){ return document.getElementById(id); }

  // ---------- small helper for talking to the device ----------
  function request(method, url, body, onDone){
    var x = new XMLHttpRequest();
    x.open(method, url, true);
    if (method === 'POST' && typeof body === 'string') {
      x.setRequestHeader('Content-Type', 'application/x-www-form-urlencoded');
    }
    x.onload = function(){ onDone(x.status, x.responseText); };
    x.onerror = function(){ onDone(0, ''); };
    x.timeout = 8000;
    x.ontimeout = function(){ onDone(0, ''); };
    x.send(body || null);
  }

  // ---------- tabs ----------
  var currentTab = 'draw';
  var tabButtons = document.querySelectorAll('.tabs button');
  function showTab(name){
    currentTab = name;
    for (var i = 0; i < tabButtons.length; i++) {
      var on = (tabButtons[i].getAttribute('data-tab') === name);
      tabButtons[i].className = on ? 'on' : '';
      $('tab-' + tabButtons[i].getAttribute('data-tab')).className = on ? 'panel on' : 'panel';
    }
    if (name === 'draw') { askForPad(); }
    if (name === 'messages') { loadPresets(); }
    if (name === 'cloud') { loadCloud(); }
    if (name === 'update' || name === 'status') { loadStatus(); }
  }
  for (var t = 0; t < tabButtons.length; t++) {
    tabButtons[t].addEventListener('click', function(){ showTab(this.getAttribute('data-tab')); });
  }

  // ---------- connection to the device ----------
  var statusEl = $('status');
  var statusText = $('statusText');
  var ws = null;
  var wsReady = false;
  var reconnectTimer = null;
  var noteTimer = null;
  var padState = 'closed';           // open | closed | busy
  var drawMode = 'pad';              // pad = my own drawing, shared = the shared canvas

  function setStatus(on, text){
    if (on) { statusEl.className = 'status live'; } else { statusEl.className = 'status'; }
    statusText.textContent = text;
  }
  function say(text){
    $('note').textContent = text;
    clearTimeout(noteTimer);
    noteTimer = setTimeout(function(){ $('note').textContent = 'draw here, it appears on the device'; }, 3000);
  }
  function clearCanvas(){
    ctx.fillStyle = '#000';
    ctx.fillRect(0, 0, canvas.width, canvas.height);
  }
  function setPad(state){
    var wasOpen = (padState === 'open');
    padState = state;
    var overlay = $('overlay');
    if (state === 'open') {
      overlay.className = 'overlay';
      if (!wasOpen) { clearCanvas(); }
    } else {
      overlay.className = 'overlay on';
      if (state === 'busy') {
        $('overlayText').textContent = 'the device is busy (game, message...). Go back to the menu or the eyes on the device, then try again.';
      } else {
        $('overlayText').textContent = 'closed on the device';
      }
    }
  }
  function askForPad(){
    if (wsReady && ws.readyState === 1) {
      if (drawMode === 'shared') { ws.send('OPENCANVAS'); } else { ws.send('OPENPAD'); }
    }
  }

  function connect(){
    setStatus(false, 'connecting');
    ws = new WebSocket('ws://' + location.hostname + ':81/');
    ws.binaryType = 'arraybuffer';
    ws.onopen = function(){
      wsReady = true;
      setStatus(true, 'live');
      if (currentTab === 'draw') { askForPad(); }
    };
    ws.onmessage = function(e){
      if (typeof e.data !== 'string') { showPicture(new Uint8Array(e.data)); return; }
      var d = e.data;
      if (d === 'SENT') say('sent!');
      else if (d === 'FAIL') say('not sent - the device is offline');
      else if (d === 'EMPTY') say('draw something first');
      else if (d === 'BUSY') setPad('busy');
      else if (d === 'DRAW,1') { if (drawMode === 'pad') setPad('open'); }
      else if (d === 'DRAW,0') { if (drawMode === 'pad') setPad('closed'); }
      else if (d === 'CANVAS,1') { if (drawMode === 'shared') setPad('open'); }
      else if (d === 'CANVAS,0') { if (drawMode === 'shared') setPad('closed'); }
      else if (d.indexOf('S:') === 0) { applyRemote(d.substring(2)); }
    };
    ws.onclose = function(){
      wsReady = false;
      setStatus(false, 'reconnecting');
      clearTimeout(reconnectTimer);
      reconnectTimer = setTimeout(connect, 1500);
    };
    ws.onerror = function(){ try{ ws.close(); }catch(err){} };
  }

  // ---------- drawing ----------
  var canvas = $('pad');
  var ctx = canvas.getContext('2d');
  clearCanvas();
  setPad('closed');

  var penSizeInput = $('penSize');
  var penSize = parseInt(penSizeInput.value, 10);
  penSizeInput.addEventListener('input', function(){
    penSize = parseInt(penSizeInput.value, 10);
    $('penVal').textContent = penSize + 'px';
  });

  var queue = [];
  function flushNow(){
    if (queue.length && wsReady && ws.readyState === 1) {
      ws.send(queue.join(';'));
      queue = [];
    }
  }
  function flushLoop(){ flushNow(); requestAnimationFrame(flushLoop); }
  requestAnimationFrame(flushLoop);

  var drawing = false;
  var lastX = 0, lastY = 0;

  function toCanvasPoint(clientX, clientY){
    var rect = canvas.getBoundingClientRect();
    var x = Math.round((clientX - rect.left) / rect.width * canvas.width);
    var y = Math.round((clientY - rect.top) / rect.height * canvas.height);
    x = Math.max(0, Math.min(canvas.width - 1, x));
    y = Math.max(0, Math.min(canvas.height - 1, y));
    return [x, y];
  }
  function localDot(x, y, size){
    ctx.fillStyle = '#fff';
    ctx.beginPath();
    ctx.arc(x, y, Math.max(0.5, size / 2), 0, Math.PI * 2);
    ctx.fill();
  }
  function localLine(x0, y0, x1, y1, size){
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = size;
    ctx.lineCap = 'round';
    ctx.beginPath();
    ctx.moveTo(x0, y0);
    ctx.lineTo(x1, y1);
    ctx.stroke();
    localDot(x1, y1, size);
  }

  canvas.addEventListener('pointerdown', function(e){
    if (padState !== 'open') return;
    canvas.setPointerCapture(e.pointerId);
    var p = toCanvasPoint(e.clientX, e.clientY);
    drawing = true;
    lastX = p[0]; lastY = p[1];
    localDot(p[0], p[1], penSize);
    queue.push('P,' + p[0] + ',' + p[1] + ',' + penSize);
  });
  canvas.addEventListener('pointermove', function(e){
    if (!drawing) return;
    var p = toCanvasPoint(e.clientX, e.clientY);
    if (p[0] === lastX && p[1] === lastY) return;
    localLine(lastX, lastY, p[0], p[1], penSize);
    queue.push('L,' + lastX + ',' + lastY + ',' + p[0] + ',' + p[1] + ',' + penSize);
    lastX = p[0]; lastY = p[1];
  });
  function stopDrawing(e){
    if (!drawing) return;
    drawing = false;
    try{ canvas.releasePointerCapture(e.pointerId); }catch(err){}
  }
  canvas.addEventListener('pointerup', stopDrawing);
  canvas.addEventListener('pointercancel', stopDrawing);
  canvas.addEventListener('contextmenu', function(e){ e.preventDefault(); });

  $('clearBtn').addEventListener('click', function(){
    if (padState !== 'open') return;
    clearCanvas();
    queue = ['CLR'];
    flushNow();
  });
  $('sendBtn').addEventListener('click', function(){
    if (padState !== 'open') return;
    queue.push('SEND');
    flushNow();
  });
  $('openBtn').addEventListener('click', askForPad);

  // ---------- preset messages ----------
  var presetInputs = [];
  var PRESET_MAX = 21;

  function cleanText(s){
    if (s.normalize) { s = s.normalize('NFD').replace(/[̀-ͯ]/g, ''); }
    return s.replace(/[^\x20-\x7E]/g, '').substring(0, PRESET_MAX);
  }
  function showPresetMsg(text, kind){
    var el = $('presetMsg');
    el.textContent = text;
    el.className = 'msg ' + (kind || '');
  }
  function buildPresetInputs(lines){
    var list = $('presetList');
    list.innerHTML = '';
    presetInputs = [];
    for (var i = 0; i < lines.length; i++) {
      var field = document.createElement('div');
      field.className = 'field';
      var label = document.createElement('label');
      var name = document.createElement('span');
      name.textContent = 'MESSAGE ' + (i + 1);
      var count = document.createElement('span');
      label.appendChild(name);
      label.appendChild(count);
      var input = document.createElement('input');
      input.type = 'text';
      input.maxLength = PRESET_MAX;
      input.value = lines[i];
      input.setAttribute('autocomplete', 'off');
      input.setAttribute('autocorrect', 'off');
      (function(inp, cnt){
        function refresh(){
          var cleaned = cleanText(inp.value);
          if (cleaned !== inp.value) { inp.value = cleaned; }
          cnt.textContent = inp.value.length + '/' + PRESET_MAX;
        }
        inp.addEventListener('input', refresh);
        refresh();
      })(input, count);
      field.appendChild(label);
      field.appendChild(input);
      list.appendChild(field);
      presetInputs.push(input);
    }
  }
  function loadPresets(){
    request('GET', '/api/presets', null, function(code, text){
      if (code !== 200) { showPresetMsg('could not reach the device', 'bad'); return; }
      var lines = text.split('\n');
      var clean = [];
      for (var i = 0; i < lines.length; i++) {
        if (lines[i].length > 0 || i < lines.length - 1) { clean.push(lines[i].replace('\r', '')); }
      }
      if (clean.length && clean[clean.length - 1] === '') { clean.pop(); }
      buildPresetInputs(clean);
      showPresetMsg('', '');
    });
  }
  function savePresets(values){
    var body = '';
    for (var i = 0; i < values.length; i++) {
      if (i > 0) { body += '&'; }
      body += 'p' + i + '=' + encodeURIComponent(values[i]);
    }
    request('POST', '/api/presets', body, function(code){
      if (code === 200) {
        showPresetMsg('saved - the device uses them right away', 'good');
        loadPresetsKeepMsg();
      } else {
        showPresetMsg('could not save, try again', 'bad');
      }
    });
  }
  function loadPresetsKeepMsg(){
    request('GET', '/api/presets', null, function(code, text){
      if (code !== 200) return;
      var lines = text.split('\n');
      if (lines.length && lines[lines.length - 1] === '') { lines.pop(); }
      for (var i = 0; i < presetInputs.length && i < lines.length; i++) {
        presetInputs[i].value = lines[i].replace('\r', '');
        presetInputs[i].dispatchEvent(new Event('input'));
      }
    });
  }
  $('savePresets').addEventListener('click', function(){
    var values = [];
    for (var i = 0; i < presetInputs.length; i++) { values.push(cleanText(presetInputs[i].value)); }
    savePresets(values);
  });
  $('resetPresets').addEventListener('click', function(){
    var values = [];
    for (var i = 0; i < presetInputs.length; i++) { values.push(''); }
    savePresets(values);
  });

  // ---------- status ----------
  var LABELS = {
    name: 'Device', version: 'Software', ip: 'Address', wifi: 'Wi-Fi', signal: 'Signal',
    cloud: 'Cloud', partner: 'Partner', memory: 'Free memory', flash: 'Room for updates', uptime: 'On for',
    mystatus: 'My status', partnerstatus: 'Their status', broker: 'Broker'
  };
  var ORDER = ['name','version','wifi','signal','ip','cloud','broker','partner','mystatus','partnerstatus','memory','flash','uptime'];

  function loadStatus(){
    request('GET', '/api/status', null, function(code, text){
      if (code !== 200) { return; }
      var data = {};
      var lines = text.split('\n');
      for (var i = 0; i < lines.length; i++) {
        var pos = lines[i].indexOf('=');
        if (pos > 0) { data[lines[i].substring(0, pos)] = lines[i].substring(pos + 1).replace('\r', ''); }
      }
      var html = '';
      for (var k = 0; k < ORDER.length; k++) {
        var key = ORDER[k];
        if (data[key] !== undefined) {
          html += '<tr><td>' + LABELS[key] + '</td><td></td></tr>';
        }
      }
      var table = $('statusTable');
      table.innerHTML = html;
      var rows = table.getElementsByTagName('tr');
      var r = 0;
      for (var k2 = 0; k2 < ORDER.length; k2++) {
        if (data[ORDER[k2]] !== undefined) {
          rows[r].getElementsByTagName('td')[1].textContent = data[ORDER[k2]];
          r++;
        }
      }
      if (data.version) { $('curVersion').textContent = data.version; }
      if (data.name) {
        $('title').textContent = data.name.toUpperCase();
        document.title = data.name;
      }
    });
  }
  $('refreshBtn').addEventListener('click', loadStatus);
  setInterval(function(){ if (currentTab === 'status') { loadStatus(); } }, 5000);

  // ---------- update (over the air) ----------
  function otaSay(text, kind){
    var el = $('otaMsg');
    el.textContent = text;
    el.className = 'msg ' + (kind || '');
  }
  function waitForDevice(tries){
    request('GET', '/api/status', null, function(code, text){
      if (code === 200) {
        otaSay('done - the device is back online', 'good');
        $('otaBtn').disabled = false;
        loadStatus();
      } else if (tries > 0) {
        setTimeout(function(){ waitForDevice(tries - 1); }, 2000);
      } else {
        otaSay('the device did not come back, check it and reload this page', 'bad');
        $('otaBtn').disabled = false;
      }
    });
  }
  $('otaBtn').addEventListener('click', function(){
    var file = $('otaFile').files[0];
    var pin = $('otaPin').value;
    if (!file) { otaSay('choose the .bin file first', 'bad'); return; }
    if (!pin) { otaSay('type the update PIN', 'bad'); return; }
    if (file.name.toLowerCase().indexOf('.bin') < 0) { otaSay('that is not a .bin file', 'bad'); return; }

    var form = new FormData();
    form.append('firmware', file, file.name);
    var x = new XMLHttpRequest();
    x.open('POST', '/update?pin=' + encodeURIComponent(pin) + '&size=' + file.size, true);
    x.upload.onprogress = function(e){
      if (e.lengthComputable) {
        $('otaBar').style.width = Math.round(e.loaded / e.total * 100) + '%';
      }
    };
    x.onload = function(){
      if (x.status === 200) {
        $('otaBar').style.width = '100%';
        otaSay('installed - the device is restarting...', 'good');
        setTimeout(function(){ waitForDevice(15); }, 3000);
      } else {
        otaSay(x.responseText || ('failed (' + x.status + ')'), 'bad');
        $('otaBtn').disabled = false;
      }
    };
    x.onerror = function(){
      otaSay('connection lost - check the device screen', 'bad');
      $('otaBtn').disabled = false;
    };
    $('otaBtn').disabled = true;
    $('otaBar').style.width = '0';
    otaSay('uploading... keep this page open', '');
    x.send(form);
  });

  // ---------- draw pad or shared canvas ----------
  function setMode(m){
    drawMode = m;
    $('modePad').className = (m === 'pad') ? 'btn-ok' : '';
    $('modeShared').className = (m === 'shared') ? 'btn-ok' : '';
    $('sendBtn').style.display = (m === 'pad') ? '' : 'none';
    setPad('closed');                // stays closed until the device answers
    askForPad();
  }
  $('modePad').addEventListener('click', function(){ setMode('pad'); });
  $('modeShared').addEventListener('click', function(){ setMode('shared'); });

  // The whole shared picture, as the 1024 bytes of the device screen
  function showPicture(bytes){
    if (drawMode !== 'shared') return;
    clearCanvas();
    ctx.fillStyle = '#fff';
    for (var i = 0; i < bytes.length && i < 1024; i++) {
      var b = bytes[i];
      if (b === 0) continue;
      var x = i % 128;
      var row = Math.floor(i / 128) * 8;
      for (var bit = 0; bit < 8; bit++) {
        if (b & (1 << bit)) { ctx.fillRect(x, row + bit, 1, 1); }
      }
    }
  }

  // Strokes that the other person draws, passed on by the device
  function applyRemote(text){
    if (drawMode !== 'shared' || padState !== 'open') return;
    var cmds = text.split(';');
    for (var i = 0; i < cmds.length; i++) {
      var p = cmds[i].split(',');
      if (p[0] === 'CLR') { clearCanvas(); }
      else if (p[0] === 'L' && p.length >= 6) { localLine(+p[1], +p[2], +p[3], +p[4], +p[5]); }
      else if (p[0] === 'P' && p.length >= 4) { localDot(+p[1], +p[2], +p[3]); }
    }
  }

  // ---------- status message and hangman word ----------
  function sayIn(id, text, kind){
    var el = $(id);
    el.textContent = text;
    el.className = 'msg ' + (kind || '');
  }
  $('statusInput').addEventListener('input', function(){
    var cleaned = cleanText(this.value);
    if (cleaned !== this.value) { this.value = cleaned; }
    $('statusCount').textContent = this.value.length + '/21';
  });
  function sendStatusText(text){
    request('POST', '/api/mystatus', 'text=' + encodeURIComponent(text), function(code){
      if (code === 200) { sayIn('statusMsg', text ? 'status set' : 'status cleared', 'good'); }
      else { sayIn('statusMsg', 'not sent - is the device connected to the cloud?', 'bad'); }
    });
  }
  $('setStatus').addEventListener('click', function(){ sendStatusText(cleanText($('statusInput').value)); });
  $('clearStatus').addEventListener('click', function(){
    $('statusInput').value = '';
    $('statusCount').textContent = '0/21';
    sendStatusText('');
  });

  function cleanWord(s){ return s.toUpperCase().replace(/[^A-Z]/g, '').substring(0, 10); }
  $('wordInput').addEventListener('input', function(){
    var cleaned = cleanWord(this.value);
    if (cleaned !== this.value) { this.value = cleaned; }
    $('wordCount').textContent = this.value.length + '/10';
  });
  $('sendWord').addEventListener('click', function(){
    var w = cleanWord($('wordInput').value);
    if (w.length < 2) { sayIn('wordMsg', 'type at least 2 letters', 'bad'); return; }
    request('POST', '/api/word', 'w=' + encodeURIComponent(w), function(code, text){
      if (code === 200) { sayIn('wordMsg', 'word sent', 'good'); $('wordInput').value = ''; $('wordCount').textContent = '0/10'; }
      else { sayIn('wordMsg', text || 'not sent - is the device connected to the cloud?', 'bad'); }
    });
  });

  // ---------- cloud settings ----------
  function parseLines(text){
    var data = {};
    var lines = text.split('\n');
    for (var i = 0; i < lines.length; i++) {
      var pos = lines[i].indexOf('=');
      if (pos > 0) { data[lines[i].substring(0, pos)] = lines[i].substring(pos + 1).replace('\r', ''); }
    }
    return data;
  }
  function loadCloud(){
    request('GET', '/api/cloud', null, function(code, text){
      if (code !== 200) { sayIn('cloudMsg', 'could not reach the device', 'bad'); return; }
      var d = parseLines(text);
      $('cloudHost').value = d.host || '';
      $('cloudPort').value = d.port || '';
      $('cloudUser').value = d.user || '';
      $('cloudPass').value = '';
      $('cloudPass').placeholder = (d.pass === 'set') ? 'leave empty to keep the current one' : 'password';
      sayIn('cloudMsg', (d.saved === 'yes') ? 'using the settings saved here' : 'using the settings from the code', '');
    });
    request('GET', '/api/status', null, function(code, text){
      if (code !== 200) { return; }
      var d = parseLines(text);
      $('cloudNow').textContent = d.cloud || '...';
    });
  }
  function afterCloudSave(){
    sayIn('cloudMsg', 'saved - the device is restarting...', 'good');
    setTimeout(function(){ loadCloud(); }, 9000);
  }
  $('saveCloud').addEventListener('click', function(){
    var pin = $('cloudPin').value;
    if (!pin) { sayIn('cloudMsg', 'type the update PIN', 'bad'); return; }
    var body = 'host=' + encodeURIComponent($('cloudHost').value) +
               '&port=' + encodeURIComponent($('cloudPort').value) +
               '&user=' + encodeURIComponent($('cloudUser').value) +
               '&pass=' + encodeURIComponent($('cloudPass').value) +
               '&pin=' + encodeURIComponent(pin);
    request('POST', '/api/cloud', body, function(code, text){
      if (code === 200) { afterCloudSave(); }
      else { sayIn('cloudMsg', text || 'could not save', 'bad'); }
    });
  });
  $('resetCloud').addEventListener('click', function(){
    var pin = $('cloudPin').value;
    if (!pin) { sayIn('cloudMsg', 'type the update PIN', 'bad'); return; }
    request('POST', '/api/cloud', 'reset=1&pin=' + encodeURIComponent(pin), function(code, text){
      if (code === 200) { afterCloudSave(); }
      else { sayIn('cloudMsg', text || 'could not reset', 'bad'); }
    });
  });

  connect();
  loadStatus();                      // fills in the device name at the top
})();
</script>
</body>
</html>
)HTMLPAGE";

// Called when the Draw pad item is opened (from the menu or from the phone)
void padEnter() {
  padFresh = true;
  padDirty = false;

  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("DRAW PAD");
  if (WiFi.status() == WL_CONNECTED) {
    display.setCursor(0, 14);
    display.println("Phone on same Wi-Fi:");
    display.setCursor(0, 26);
    String ip = WiFi.localIP().toString();
    display.println(ip);
    display.setCursor(0, 38);
    String host = String(clientId) + ".local";
    display.println(host);
  } else {
    display.setCursor(0, 20);
    display.println("No Wi-Fi connection");
    display.setCursor(0, 32);
    display.println("(menu > Wi-Fi)");
  }
  display.setCursor(0, 54);
  display.println("A:send  B:menu");
  display.display();
}

// Messages from the phone over the websocket
void padEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  if (type == WStype_CONNECTED) {
    // tell the page what is open on the device right now
    if (screen == SCR_DRAW) {
      padSocket.sendTXT(num, "DRAW,1");
    } else {
      padSocket.sendTXT(num, "DRAW,0");
    }
    if (screen == SCR_CANVAS) {
      padSocket.sendTXT(num, "CANVAS,1");
    } else {
      padSocket.sendTXT(num, "CANVAS,0");
    }
    return;
  }
  if (type != WStype_TEXT) {
    return;
  }

  // The page asks to open the private pad on the device
  if (length >= 7 && memcmp(payload, "OPENPAD", 7) == 0) {
    if (screen == SCR_DRAW) {
      padSocket.sendTXT(num, "DRAW,1");
    } else if (screen == SCR_EYES || screen == SCR_MENU || screen == SCR_CLOCKS || screen == SCR_CANVAS) {
      if (screen == SCR_CANVAS) {
        canvasLeave();
        padSocket.broadcastTXT("CANVAS,0");
      }
      screen = SCR_DRAW;
      lastActivity = millis();
      padEnter();
      padSocket.broadcastTXT("DRAW,1");
    } else {
      padSocket.sendTXT(num, "BUSY");
    }
    return;
  }

  // The page asks to open the shared canvas on the device
  if (length >= 10 && memcmp(payload, "OPENCANVAS", 10) == 0) {
    if (screen == SCR_CANVAS) {
      padSocket.sendTXT(num, "CANVAS,1");
      if (!padFresh) {
        padSocket.sendBIN(num, display.getBuffer(), 1024);
      }
    } else if (screen == SCR_EYES || screen == SCR_MENU || screen == SCR_CLOCKS || screen == SCR_DRAW) {
      if (screen == SCR_DRAW) {
        padSocket.broadcastTXT("DRAW,0");
      }
      lastActivity = millis();
      canvasEnter();
    } else {
      padSocket.sendTXT(num, "BUSY");
    }
    return;
  }

  // Drawing commands only count while the pad or the canvas is open on the device
  if (screen == SCR_DRAW) {
    padHandleMessage(payload, length, false);
  } else if (screen == SCR_CANVAS) {
    canvasLocalCommands(payload, length);
  } else {
    padSocket.sendTXT(num, "DRAW,0");
    padSocket.sendTXT(num, "CANVAS,0");
  }
}

// ---- Web pages and small answers ----
void webHandlePage() {
  padServer.send_P(200, "text/html", INDEX_HTML);
}

// One message per line
void webHandleGetPresets() {
  String out = "";
  for (int i = 0; i < PRESET_COUNT; i++) {
    out += presetTexts[i];
    out += "\n";
  }
  padServer.send(200, "text/plain", out);
}

// The page sends p0=...&p1=...&p2=... and we save them
void webHandleSetPresets() {
  for (int i = 0; i < PRESET_COUNT; i++) {
    String argName = "p" + String(i);
    if (padServer.hasArg(argName)) {
      presetSet(i, padServer.arg(argName));
    }
  }
  presetSave();
  padServer.send(200, "text/plain", "OK");
}

// key=value lines, the page turns them into the Status table
void webHandleStatus() {
  String out = "";
  out += "name=";
  out += MY_NAME;
  out += "'s device\n";
  out += "version=";
  out += FIRMWARE_VERSION;
  out += "\n";
  out += "wifi=";
  out += WiFi.SSID();
  out += "\n";
  out += "signal=";
  out += String(WiFi.RSSI());
  out += " dBm\n";
  out += "ip=";
  out += WiFi.localIP().toString();
  out += "\n";
  out += "cloud=";
  if (mqtt.connected()) {
    out += "connected";
  } else {
    out += "offline";
    if (lastCloudError != 0) {
      out += " (error ";
      out += String(lastCloudError);
      out += ")";
    }
  }
  out += "\n";
  out += "partner=";
  out += partnerOnline ? "online" : "offline";
  out += "\n";
  out += "mystatus=";
  out += myStatus;
  out += "\n";
  out += "partnerstatus=";
  out += partnerStatus;
  out += "\n";
  out += "broker=";
  out += cloudHost;
  out += "\n";
  out += "memory=";
  out += String(ESP.getFreeHeap());
  out += " bytes\n";
  out += "flash=";
  out += String(ESP.getFreeSketchSpace() / 1024);
  out += " KB\n";
  out += "uptime=";
  out += String(millis() / 60000);
  out += " min\n";
  padServer.send(200, "text/plain", out);
}

// ---- Update over the air ----
bool otaBusy = false;             // an update is running (the screen belongs to it)
bool otaAuthorized = false;       // the PIN was right
bool otaFailed = false;
unsigned long restartAt = 0;      // when to restart after a good update (0 = never)
size_t otaTotal = 0;              // bytes received so far
size_t otaExpected = 0;           // bytes the phone says it will send
int otaLastPercent = -1;

void otaShow(const char* line2, int percent) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("UPDATING...");
  display.setCursor(0, 14);
  display.println(line2);
  display.drawRect(0, 40, 128, 12, SSD1306_WHITE);
  display.fillRect(2, 42, (124 * percent) / 100, 8, SSD1306_WHITE);
  display.setCursor(0, 56);
  display.print(percent);
  display.println("%");
  display.display();
}

// Called many times while the file arrives, in small pieces
void otaUpload() {
  HTTPUpload& upload = padServer.upload();

  if (upload.status == UPLOAD_FILE_START) {
    otaFailed = false;
    otaAuthorized = false;
    otaTotal = 0;
    otaLastPercent = -1;
    otaExpected = padServer.arg("size").toInt();
    if (padServer.arg("pin") != OTA_PIN) {
      return;                     // wrong PIN: ignore the file
    }
    otaAuthorized = true;
    otaBusy = true;
    if (mqtt.connected()) {
      mqtt.disconnect();          // free memory and the connection
    }
    uint32_t room = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (otaExpected > room || !Update.begin(room)) {
      otaFailed = true;
      return;
    }
    otaShow("Do not unplug", 0);

  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!otaAuthorized || otaFailed) {
      return;
    }
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      otaFailed = true;
      return;
    }
    otaTotal += upload.currentSize;
    if (otaExpected > 0) {
      int percent = (int)((otaTotal * 100UL) / otaExpected);
      if (percent > 100) {
        percent = 100;
      }
      if (percent >= otaLastPercent + 5) {
        otaLastPercent = percent;
        otaShow("Do not unplug", percent);
      }
    }

  } else if (upload.status == UPLOAD_FILE_END) {
    if (!otaAuthorized || otaFailed) {
      return;
    }
    if (!Update.end(true)) {
      otaFailed = true;
    }

  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (otaAuthorized) {
      Update.end();
      otaBusy = false;
    }
  }
}

// Called once the whole upload is over: answer the phone
void otaDone() {
  if (!otaAuthorized) {
    padServer.send(401, "text/plain", "Wrong PIN");
    return;
  }
  if (otaFailed) {
    otaBusy = false;
    padServer.send(500, "text/plain", "Update failed - nothing was changed. Is the file too big?");
    return;
  }
  padServer.send(200, "text/plain", "OK");
  otaShow("Done! Restarting", 100);
  restartAt = millis() + 1500;
}

// ---- Status message, hangman word and cloud settings from the phone page ----
void webHandleSetStatus() {
  String text = padServer.arg("text");
  char clean[24];
  statusCopy(clean, text.c_str(), text.length());
  if (sendStatus(clean)) {
    padServer.send(200, "text/plain", "OK");
  } else {
    padServer.send(503, "text/plain", "Not connected to the cloud");
  }
}

void webHandleSendWord() {
  String w = padServer.arg("w");
  char word[HANG_MAX + 1];
  int n = 0;
  for (unsigned int i = 0; i < w.length() && n < HANG_MAX; i++) {
    char c = w.charAt(i);
    if (c >= 'a' && c <= 'z') {
      c = c - 'a' + 'A';
    }
    if (c >= 'A' && c <= 'Z') {
      word[n] = c;
      n = n + 1;
    }
  }
  word[n] = '\0';
  if (n < 2) {
    padServer.send(400, "text/plain", "Use 2 to 10 letters");
    return;
  }
  if (hangSendWord(word)) {
    padServer.send(200, "text/plain", "OK");
  } else {
    padServer.send(503, "text/plain", "Not connected to the cloud");
  }
}

// The password is never sent back to the page
void webHandleGetCloud() {
  String out = "";
  out += "host=";
  out += cloudHost;
  out += "\n";
  out += "port=";
  out += String(cloudPort);
  out += "\n";
  out += "user=";
  out += cloudUser;
  out += "\n";
  out += "pass=";
  if (cloudPass[0] != '\0') {
    out += "set";
  } else {
    out += "empty";
  }
  out += "\n";
  out += "saved=";
  if (cloudSavedOnChip) {
    out += "yes";
  } else {
    out += "no";
  }
  out += "\n";
  padServer.send(200, "text/plain", out);
}

void webHandleSetCloud() {
  if (padServer.arg("pin") != OTA_PIN) {
    padServer.send(401, "text/plain", "Wrong PIN");
    return;
  }
  if (padServer.arg("reset") == "1") {
    cloudForget();
    padServer.send(200, "text/plain", "OK");
    restartAt = millis() + 1500;
    return;
  }

  String host = padServer.arg("host");
  host.trim();
  String user = padServer.arg("user");
  user.trim();
  String pass = padServer.arg("pass");
  int port = padServer.arg("port").toInt();

  if (host.length() == 0 || host.length() > 63) {
    padServer.send(400, "text/plain", "The address is empty or too long");
    return;
  }
  if (host.indexOf("://") >= 0 || host.indexOf('/') >= 0 || host.indexOf(':') >= 0 || host.indexOf(' ') >= 0) {
    padServer.send(400, "text/plain", "Only the address: no https:// and no port");
    return;
  }
  if (port < 1 || port > 65535) {
    padServer.send(400, "text/plain", "The port must be a number, like 8883");
    return;
  }
  if (user.length() > 39 || pass.length() > 47) {
    padServer.send(400, "text/plain", "The username or password is too long");
    return;
  }
  if (pass.length() == 0) {
    pass = String(cloudPass);               // empty = keep the password that is saved now
  }

  cloudSave(host.c_str(), port, user.c_str(), pass.c_str());
  padServer.send(200, "text/plain", "OK");
  restartAt = millis() + 1500;              // restart, to connect with the new settings
}

// Start the web server, the websocket and the .local name (once, when Wi-Fi is up)
void webStart() {
  padServer.on("/", HTTP_GET, webHandlePage);
  padServer.on("/api/presets", HTTP_GET, webHandleGetPresets);
  padServer.on("/api/presets", HTTP_POST, webHandleSetPresets);
  padServer.on("/api/status", HTTP_GET, webHandleStatus);
  padServer.on("/update", HTTP_POST, otaDone, otaUpload);
  padServer.on("/api/mystatus", HTTP_POST, webHandleSetStatus);
  padServer.on("/api/word", HTTP_POST, webHandleSendWord);
  padServer.on("/api/cloud", HTTP_GET, webHandleGetCloud);
  padServer.on("/api/cloud", HTTP_POST, webHandleSetCloud);
  padServer.begin();
  padSocket.begin();
  padSocket.onEvent(padEvent);
  MDNS.begin(clientId);
  MDNS.addService("http", "tcp", 80);
  padStarted = true;
}

// ===========================================================================
// DINO GAME
// ===========================================================================
int score = 0;                                  // shared by both games

bool paused = false;
int pauseSelected = 0;                          // 0 = Continue, 1 = Exit
bool gameOver = false;
int gameOverSelected = 0;                       // 0 = Retry, 1 = Games
unsigned long gameOverAt = 0;
const unsigned long GAMEOVER_DELAY_MS = 500;    // ignore buttons this long
bool newBest = false;

const int GROUND_Y = 56;
const int DINO_X = 10;
const int DINO_W = 16;
const int DINO_H = 13;
const int DINO_STAND_Y = GROUND_Y - DINO_H;

const int GRAVITY = 1;
const int JUMP_SPEED = -8;

const int CACTUS_W = 8;
const int CACTUS_H = 14;
const int BIRD_W = 16;
const int BIRD_H = 10;
const int BIRD_LOW_Y = 40;
const int BIRD_HIGH_Y = 28;

const int TYPE_CACTUS = 0;
const int TYPE_BIRD_LOW = 1;
const int TYPE_BIRD_HIGH = 2;
const int BIRDS_FROM_SCORE = 3;

const int BASE_SPEED = 3;
const int MAX_SPEED = 6;
const int POINTS_PER_SPEEDUP = 5;

const int MAX_LIVES = 3;
const int INVINCIBLE_FRAMES = 60;

// T-rex, 16 wide x 13 tall
const unsigned char dinoBitmap[] PROGMEM = {
  0x00, 0x3E,
  0x00, 0x7F,
  0x00, 0x6F,
  0x00, 0x7F,
  0x00, 0x7C,
  0x00, 0xF8,
  0x03, 0xFA,
  0x07, 0xFA,
  0xFF, 0xF0,
  0x3F, 0xF0,
  0x0F, 0xE0,
  0x06, 0x60,
  0x07, 0x70
};

// Cactus, 8 wide x 14 tall
const unsigned char cactusBitmap[] PROGMEM = {
  0x18, 0x18, 0x58, 0x5A, 0x5A, 0x5E, 0x78,
  0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18
};

// Bird, wings up, 16 wide x 10 tall
const unsigned char birdUpBitmap[] PROGMEM = {
  0x08, 0x10,
  0x0C, 0x30,
  0x06, 0x60,
  0x03, 0xC0,
  0x5F, 0xFC,
  0xFF, 0xFE,
  0x3F, 0xF8,
  0x00, 0x00,
  0x00, 0x00,
  0x00, 0x00
};

// Bird, wings down, 16 wide x 10 tall
const unsigned char birdDownBitmap[] PROGMEM = {
  0x00, 0x00,
  0x00, 0x00,
  0x00, 0x00,
  0x00, 0x00,
  0x5F, 0xFC,
  0xFF, 0xFE,
  0x3F, 0xF8,
  0x03, 0xC0,
  0x06, 0x60,
  0x0C, 0x30
};

// Heart, 7 wide x 6 tall
const unsigned char heartBitmap[] PROGMEM = {
  0x6C, 0xFE, 0xFE, 0x7C, 0x38, 0x10
};

int dinoY = DINO_STAND_Y;
int dinoSpeed = 0;
bool dinoOnGround = true;

int obstacleType = TYPE_CACTUS;
int obstacleX = 128;
int obstacleY = GROUND_Y - CACTUS_H;
int obstacleW = CACTUS_W;
int obstSpeed = BASE_SPEED;

unsigned long frameCount = 0;

int lives = MAX_LIVES;
int invincibleFrames = 0;

void recordDinoScore() {
  if (score > save.myDino) {
    save.myDino = score;
    newBest = true;
    saveWrite();
    publishScore(tOutScoreDino, save.myDino);
  }
}

void spawnObstacle() {
  obstacleX = 128 + random(0, 60);

  int roll = random(0, 10);
  if (score < BIRDS_FROM_SCORE || roll < 6) {
    obstacleType = TYPE_CACTUS;
    obstacleW = CACTUS_W;
    obstacleY = GROUND_Y - CACTUS_H;
  } else if (roll < 8) {
    obstacleType = TYPE_BIRD_LOW;
    obstacleW = BIRD_W;
    obstacleY = BIRD_LOW_Y;
  } else {
    obstacleType = TYPE_BIRD_HIGH;
    obstacleW = BIRD_W;
    obstacleY = BIRD_HIGH_Y;
  }
}

void dinoReset() {
  randomSeed(millis());
  dinoY = DINO_STAND_Y;
  dinoSpeed = 0;
  dinoOnGround = true;
  score = 0;
  obstSpeed = BASE_SPEED;
  lives = MAX_LIVES;
  invincibleFrames = 0;
  gameOver = false;
  gameOverSelected = 0;
  newBest = false;
  spawnObstacle();
}

bool dinoHitsObstacle() {
  int dinoLeft = DINO_X + 5;
  int dinoRight = DINO_X + 14;
  int dinoTop = dinoY + 2;
  int dinoBottom = dinoY + DINO_H;

  int obstLeft;
  int obstRight;
  int obstTop;
  int obstBottom;

  if (obstacleType == TYPE_CACTUS) {
    obstLeft = obstacleX + 1;
    obstRight = obstacleX + CACTUS_W - 1;
    obstTop = obstacleY;
    obstBottom = obstacleY + CACTUS_H;
  } else {
    obstLeft = obstacleX + 1;
    obstRight = obstacleX + BIRD_W - 1;
    obstTop = obstacleY + 4;
    obstBottom = obstacleY + 7;
  }

  bool overlapX = (dinoRight > obstLeft) && (dinoLeft < obstRight);
  bool overlapY = (dinoBottom > obstTop) && (dinoTop < obstBottom);
  return overlapX && overlapY;
}

void dinoUpdate(bool jumpPressed) {
  frameCount = frameCount + 1;

  if (jumpPressed && dinoOnGround) {
    dinoSpeed = JUMP_SPEED;
    dinoOnGround = false;
  }

  if (!dinoOnGround) {
    dinoY = dinoY + dinoSpeed;
    dinoSpeed = dinoSpeed + GRAVITY;
    if (dinoY >= DINO_STAND_Y) {
      dinoY = DINO_STAND_Y;
      dinoSpeed = 0;
      dinoOnGround = true;
    }
  }

  obstSpeed = BASE_SPEED + score / POINTS_PER_SPEEDUP;
  if (obstSpeed > MAX_SPEED) {
    obstSpeed = MAX_SPEED;
  }

  obstacleX = obstacleX - obstSpeed;
  if (obstacleX + obstacleW < 0) {
    score = score + 1;
    spawnObstacle();
  }

  if (invincibleFrames > 0) {
    invincibleFrames = invincibleFrames - 1;
  }

  if (invincibleFrames == 0 && dinoHitsObstacle()) {
    lives = lives - 1;
    if (lives <= 0) {
      gameOver = true;
      gameOverAt = millis();
      recordDinoScore();
    } else {
      invincibleFrames = INVINCIBLE_FRAMES;
    }
  }
}

void dinoDraw(int barWidth) {
  display.clearDisplay();
  display.drawLine(0, GROUND_Y, 127, GROUND_Y, SSD1306_WHITE);

  bool hideDino = (invincibleFrames > 0) && ((invincibleFrames / 4) % 2 == 1);
  if (!hideDino) {
    display.drawBitmap(DINO_X, dinoY, dinoBitmap, DINO_W, DINO_H, SSD1306_WHITE);
  }

  if (obstacleType == TYPE_CACTUS) {
    display.drawBitmap(obstacleX, obstacleY, cactusBitmap, CACTUS_W, CACTUS_H, SSD1306_WHITE);
  } else {
    int flap = (frameCount / 6) % 2;
    if (flap == 0) {
      display.drawBitmap(obstacleX, obstacleY, birdUpBitmap, BIRD_W, BIRD_H, SSD1306_WHITE);
    } else {
      display.drawBitmap(obstacleX, obstacleY, birdDownBitmap, BIRD_W, BIRD_H, SSD1306_WHITE);
    }
  }

  for (int i = 0; i < lives; i++) {
    display.drawBitmap(i * 9, 0, heartBitmap, 7, 6, SSD1306_WHITE);
  }

  display.setCursor(104, 0);
  display.print(score);

  if (barWidth > 0) {
    display.fillRect(0, 60, barWidth, 4, SSD1306_WHITE);
  }
  present(false);
}

// ===========================================================================
// SNAKE GAME
// ===========================================================================
const int GRID_W = 31;
const int GRID_H = 13;
const int CELL = 4;
const int BOARD_X = 2;
const int BOARD_Y = 11;
const int MAX_SNAKE = GRID_W * GRID_H;

const int DIR_UP = 0;
const int DIR_RIGHT = 1;
const int DIR_DOWN = 2;
const int DIR_LEFT = 3;

const int SNAKE_START_FRAMES = 6;
const int SNAKE_MIN_FRAMES = 3;
const int APPLES_PER_SPEEDUP = 4;

int snakeX[MAX_SNAKE];
int snakeY[MAX_SNAKE];
int snakeLen = 3;
int snakeDir = DIR_RIGHT;
int turnQueued = 0;
int snakeFrame = 0;
int moveFrames = SNAKE_START_FRAMES;

int foodX = 0;
int foodY = 0;

void recordSnakeScore() {
  if (score > save.mySnake) {
    save.mySnake = score;
    newBest = true;
    saveWrite();
    publishScore(tOutScoreSnake, save.mySnake);
  }
}

void placeFood() {
  bool onSnake = true;
  while (onSnake) {
    foodX = random(0, GRID_W);
    foodY = random(0, GRID_H);
    onSnake = false;
    for (int i = 0; i < snakeLen; i++) {
      if (snakeX[i] == foodX && snakeY[i] == foodY) {
        onSnake = true;
      }
    }
  }
}

void snakeReset() {
  randomSeed(millis());
  snakeLen = 3;
  snakeX[0] = GRID_W / 2;       snakeY[0] = GRID_H / 2;
  snakeX[1] = GRID_W / 2 - 1;   snakeY[1] = GRID_H / 2;
  snakeX[2] = GRID_W / 2 - 2;   snakeY[2] = GRID_H / 2;
  snakeDir = DIR_RIGHT;
  turnQueued = 0;
  snakeFrame = 0;
  moveFrames = SNAKE_START_FRAMES;
  score = 0;
  gameOver = false;
  gameOverSelected = 0;
  newBest = false;
  placeFood();
}

void snakeDie() {
  gameOver = true;
  gameOverAt = millis();
  recordSnakeScore();
}

void snakeUpdate(bool leftPressed, bool rightPressed) {
  if (turnQueued == 0) {
    if (leftPressed) {
      turnQueued = -1;
    } else if (rightPressed) {
      turnQueued = 1;
    }
  }

  snakeFrame = snakeFrame + 1;
  if (snakeFrame < moveFrames) {
    return;
  }
  snakeFrame = 0;

  if (turnQueued == -1) {
    snakeDir = snakeDir - 1;
    if (snakeDir < 0) {
      snakeDir = 3;
    }
  } else if (turnQueued == 1) {
    snakeDir = snakeDir + 1;
    if (snakeDir > 3) {
      snakeDir = 0;
    }
  }
  turnQueued = 0;

  int newX = snakeX[0];
  int newY = snakeY[0];
  if (snakeDir == DIR_UP) {
    newY = newY - 1;
  } else if (snakeDir == DIR_RIGHT) {
    newX = newX + 1;
  } else if (snakeDir == DIR_DOWN) {
    newY = newY + 1;
  } else {
    newX = newX - 1;
  }

  if (newX < 0 || newX >= GRID_W || newY < 0 || newY >= GRID_H) {
    snakeDie();
    return;
  }

  bool eating = (newX == foodX && newY == foodY && snakeLen < MAX_SNAKE);

  int checkLen = snakeLen;
  if (!eating) {
    checkLen = snakeLen - 1;
  }
  for (int i = 0; i < checkLen; i++) {
    if (snakeX[i] == newX && snakeY[i] == newY) {
      snakeDie();
      return;
    }
  }

  if (eating) {
    snakeLen = snakeLen + 1;
  }

  for (int i = snakeLen - 1; i > 0; i--) {
    snakeX[i] = snakeX[i - 1];
    snakeY[i] = snakeY[i - 1];
  }
  snakeX[0] = newX;
  snakeY[0] = newY;

  if (eating) {
    score = score + 1;

    moveFrames = SNAKE_START_FRAMES - score / APPLES_PER_SPEEDUP;
    if (moveFrames < SNAKE_MIN_FRAMES) {
      moveFrames = SNAKE_MIN_FRAMES;
    }

    if (snakeLen < MAX_SNAKE) {
      placeFood();
    } else {
      snakeDie();
    }
  }
}

void snakeDraw(int barWidth) {
  display.clearDisplay();

  display.setCursor(0, 0);
  display.print("SNAKE");
  display.setCursor(104, 0);
  display.print(score);
  display.drawRect(0, 9, 128, 55, SSD1306_WHITE);

  display.drawRect(BOARD_X + foodX * CELL, BOARD_Y + foodY * CELL, 3, 3, SSD1306_WHITE);

  for (int i = 1; i < snakeLen; i++) {
    display.fillRect(BOARD_X + snakeX[i] * CELL, BOARD_Y + snakeY[i] * CELL, 3, 3, SSD1306_WHITE);
  }
  display.fillRect(BOARD_X + snakeX[0] * CELL, BOARD_Y + snakeY[0] * CELL, 4, 4, SSD1306_WHITE);

  if (barWidth > 0) {
    display.fillRect(0, 7, barWidth, 2, SSD1306_WHITE);
  }
  present(false);
}

// ===========================================================================
// FLAPPY BIRD
// One press (A or B) makes the bird flap up. Fly through the gaps in the pipes.
// ===========================================================================
const int FLAP_X = 24;            // the bird stays here, the pipes move
const int FLAP_R = 3;             // radius of the bird
const int FLAP_GRAVITY = 1;
const int FLAP_JUMP = -4;         // speed upwards after a flap (rises about 10 pixels)
const int FLAP_MAX_FALL = 4;
const int FLAP_PIPE_W = 10;
const int FLAP_GAP = 26;          // the opening between top and bottom pipe
const int FLAP_SPACING = 64;      // distance between two pipes
const int FLAP_SPEED = 2;         // pixels per frame that the pipes move

int flapY = 30;
int flapSpeed = 0;
bool flapStarted = false;         // the bird waits for the first press
int pipeX[2];
int pipeGapTop[2];
bool pipePassed[2];
unsigned long flapFrames = 0;

void recordFlappyScore() {
  if (score > save.myFlappy) {
    save.myFlappy = score;
    newBest = true;
    saveWrite();
    char t[80];
    topicScore(t, MY_SIDE, "flappy");
    publishScore(t, save.myFlappy);
  }
}

// Puts pipe number i at position x, with the opening at a random height
void flappyNewPipe(int i, int x) {
  pipeX[i] = x;
  pipeGapTop[i] = random(10, 64 - 10 - FLAP_GAP + 1);   // the opening stays away from the edges
  pipePassed[i] = false;
}

void flappyReset() {
  randomSeed(millis());
  flapY = 30;
  flapSpeed = 0;
  flapStarted = false;
  flapFrames = 0;
  score = 0;
  gameOver = false;
  gameOverSelected = 0;
  newBest = false;
  flappyNewPipe(0, 128 + 20);
  flappyNewPipe(1, 128 + 20 + FLAP_SPACING);
}

void flappyUpdate(bool flap) {
  flapFrames = flapFrames + 1;
  if (flap) {
    flapStarted = true;
    flapSpeed = FLAP_JUMP;
  }
  if (!flapStarted) {
    return;
  }

  flapY = flapY + flapSpeed;
  flapSpeed = flapSpeed + FLAP_GRAVITY;
  if (flapSpeed > FLAP_MAX_FALL) {
    flapSpeed = FLAP_MAX_FALL;
  }

  for (int i = 0; i < 2; i++) {
    pipeX[i] = pipeX[i] - FLAP_SPEED;
    // the bird flew past this pipe: one point
    if (!pipePassed[i] && pipeX[i] + FLAP_PIPE_W < FLAP_X - FLAP_R) {
      pipePassed[i] = true;
      score = score + 1;
    }
    // the pipe left the screen: it comes back behind the other pipe
    if (pipeX[i] + FLAP_PIPE_W < 0) {
      int other = 1 - i;
      flappyNewPipe(i, pipeX[other] + FLAP_SPACING);
    }
  }

  bool hit = false;
  if (flapY - FLAP_R < 0 || flapY + FLAP_R > 63) {
    hit = true;                                // the top or the bottom of the screen
  }
  for (int i = 0; i < 2; i++) {
    bool overlapX = (FLAP_X + FLAP_R >= pipeX[i]) && (FLAP_X - FLAP_R <= pipeX[i] + FLAP_PIPE_W - 1);
    if (overlapX) {
      if (flapY - FLAP_R < pipeGapTop[i] || flapY + FLAP_R > pipeGapTop[i] + FLAP_GAP) {
        hit = true;
      }
    }
  }
  if (hit) {
    gameOver = true;
    gameOverAt = millis();
    recordFlappyScore();
  }
}

void flappyDraw(int barWidth) {
  display.clearDisplay();

  for (int i = 0; i < 2; i++) {
    int x = pipeX[i];
    int top = pipeGapTop[i];
    int bottom = top + FLAP_GAP;
    // the pipe body is an outline, the mouth of the pipe is solid
    display.drawRect(x, -1, FLAP_PIPE_W, top + 1, SSD1306_WHITE);
    display.drawRect(x, bottom, FLAP_PIPE_W, 64 - bottom + 1, SSD1306_WHITE);
    display.fillRect(x - 1, top - 4, FLAP_PIPE_W + 2, 4, SSD1306_WHITE);
    display.fillRect(x - 1, bottom, FLAP_PIPE_W + 2, 4, SSD1306_WHITE);
  }

  display.fillCircle(FLAP_X, flapY, FLAP_R, SSD1306_WHITE);
  display.drawPixel(FLAP_X + 1, flapY - 1, SSD1306_BLACK);          // the eye
  display.drawPixel(FLAP_X + FLAP_R + 1, flapY, SSD1306_WHITE);     // the beak

  display.fillRect(98, 0, 30, 9, SSD1306_BLACK);
  display.setCursor(104, 0);
  display.print(score);

  if (!flapStarted) {
    display.fillRect(34, 50, 62, 10, SSD1306_BLACK);
    display.setCursor(36, 52);
    display.print("Press A/B");
  }
  if (barWidth > 0) {
    display.fillRect(0, 60, barWidth, 4, SSD1306_WHITE);
  }
  present(false);
}

// ===========================================================================
// DRAWING THE MENUS
// ===========================================================================
bool inGameplay() {
  return ((screen == SCR_DINO || screen == SCR_SNAKE || screen == SCR_FLAPPY) && !paused && !gameOver);
}

// Small connection symbol in the top right corner
void drawStatus() {
  if (mqtt.connected()) {
    if (partnerOnline) {
      display.setCursor(116, 0);
      display.write(3);                 // a heart: he/she is online
    } else {
      display.setCursor(98, 0);
      display.print("cloud");
    }
  } else if (WiFi.status() == WL_CONNECTED) {
    display.setCursor(104, 0);
    display.print("wifi");
  } else {
    display.setCursor(110, 0);
    display.print("off");
  }
}

// Shows up to 4 rows of the text in labels[], with an arrow at the selected one
void drawList(const char* title, int count, int sel, bool showStatus) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print(title);
  if (showStatus) {
    drawStatus();
  }

  int top = 0;
  if (sel >= 4) {
    top = sel - 3;
  }
  for (int row = 0; row < 4; row++) {
    int i = top + row;
    if (i >= count) {
      break;
    }
    display.setCursor(0, 16 + row * 12);
    if (i == sel) {
      display.print("> ");
    } else {
      display.print("  ");
    }
    display.print(labels[i]);
  }
  present(true);
}

void drawPauseMenu() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("=== PAUSED ===");

  display.setCursor(0, 20);
  if (pauseSelected == 0) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.println("Continue");

  display.setCursor(0, 32);
  if (pauseSelected == 1) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.println("Exit to games");
  present(false);
}

void drawGameOver(int best) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("= GAME OVER =");

  display.setCursor(0, 14);
  display.print("Score: ");
  display.println(score);

  display.setCursor(0, 24);
  display.print("Best:  ");
  display.print(best);
  if (newBest) {
    display.print("  NEW!");
  }

  display.setCursor(0, 40);
  if (gameOverSelected == 0) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.println("Retry");

  display.setCursor(0, 52);
  if (gameOverSelected == 1) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.println("Games");
  present(false);
}

void printScoreValue(int value) {
  if (value < 0) {
    display.print("-");
  } else {
    display.print(value);
  }
}

// Prints at most maxChars letters of a text, so a long name can never wrap
void printClipped(const char* text, int maxChars) {
  for (int i = 0; i < maxChars && text[i] != '\0'; i++) {
    display.print(text[i]);
  }
}

void drawScores() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("== SCORES ==");

  // Three columns: game name (x 0), your score (x 42), the other score (x 84).
  // The last column has 44 pixels = 7 letters, enough for a name like "Robin".
  display.setCursor(42, 12);
  display.print("You");
  display.setCursor(84, 12);
  printClipped(OTHER_NAME, 7);

  display.setCursor(0, 24);
  display.print("Dino");
  display.setCursor(42, 24);
  printScoreValue(save.myDino);
  display.setCursor(84, 24);
  printScoreValue(partnerDino);

  display.setCursor(0, 35);
  display.print("Snake");
  display.setCursor(42, 35);
  printScoreValue(save.mySnake);
  display.setCursor(84, 35);
  printScoreValue(partnerSnake);

  display.setCursor(0, 46);
  display.print("Flappy");
  display.setCursor(42, 46);
  printScoreValue(save.myFlappy);
  display.setCursor(84, 46);
  printScoreValue(partnerFlappy);

  display.setCursor(0, 57);
  display.print("A or B = back");
  present(true);
}

// ===========================================================================
// CLOCKS (the time comes from the internet, so it needs Wi-Fi once)
// ===========================================================================
bool timeStarted = false;

// Fills in the local time of one time zone. Returns false if the time is not known yet.
bool clockGet(const char* tz, struct tm* out) {
  time_t now = time(nullptr);
  if (now < 1700000000) {
    return false;                  // not set yet (this number is a date in 2023)
  }
  setenv("TZ", tz, 1);
  tzset();
  localtime_r(&now, out);
  return true;
}

void drawSun(int cx, int cy) {
  display.fillCircle(cx, cy, 2, SSD1306_WHITE);
  display.drawPixel(cx - 4, cy, SSD1306_WHITE);
  display.drawPixel(cx + 4, cy, SSD1306_WHITE);
  display.drawPixel(cx, cy - 4, SSD1306_WHITE);
  display.drawPixel(cx, cy + 4, SSD1306_WHITE);
  display.drawPixel(cx - 3, cy - 3, SSD1306_WHITE);
  display.drawPixel(cx + 3, cy - 3, SSD1306_WHITE);
  display.drawPixel(cx - 3, cy + 3, SSD1306_WHITE);
  display.drawPixel(cx + 3, cy + 3, SSD1306_WHITE);
}

void drawMoon(int cx, int cy) {
  display.fillCircle(cx, cy, 4, SSD1306_WHITE);
  display.fillCircle(cx + 3, cy - 2, 3, SSD1306_BLACK);   // cuts a bite out of the circle
}

// One clock: big time on the left, city + date on the right, sun or moon in between
void drawOneClock(int top, const char* city, const char* tz) {
  struct tm t;
  if (!clockGet(tz, &t)) {
    return;
  }
  static const char* dayNames[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

  char timeText[8];
  snprintf(timeText, sizeof(timeText), "%02d:%02d", t.tm_hour, t.tm_min);
  display.setTextSize(2);
  display.setCursor(0, top + 6);
  display.print(timeText);
  display.setTextSize(1);

  // night = between 22:00 and 07:00
  if (t.tm_hour >= 22 || t.tm_hour < 7) {
    drawMoon(66, top + 14);
  } else {
    drawSun(66, top + 14);
  }

  display.setCursor(74, top + 7);
  printClipped(city, 9);
  char dateText[16];
  snprintf(dateText, sizeof(dateText), "%s %d/%d", dayNames[t.tm_wday], t.tm_mday, t.tm_mon + 1);
  display.setCursor(74, top + 18);
  printClipped(dateText, 9);
}

void drawClocks() {
  display.clearDisplay();
  struct tm t;
  if (!clockGet(MY_TZ, &t)) {
    display.setCursor(0, 0);
    display.println("CLOCKS");
    display.setCursor(0, 20);
    if (WiFi.status() == WL_CONNECTED) {
      display.println("Setting the time...");
    } else {
      display.println("No Wi-Fi, no time");
    }
    display.setCursor(0, 52);
    display.println("A or B = back");
    present(true);
    return;
  }
  drawOneClock(0, MY_CITY, MY_TZ);
  display.drawFastHLine(0, 31, 128, SSD1306_WHITE);
  drawOneClock(34, OTHER_CITY, OTHER_TZ);
  present(true);
}

void drawInbox() {
  int total = inboxTotal();
  display.clearDisplay();
  display.setCursor(0, 0);

  if (total == 0) {
    display.println("INBOX");
    display.setCursor(0, 24);
    display.println("No new messages");
    display.setCursor(0, 52);
    display.println("A or B = back");
    present(true);
    return;
  }

  display.print("INBOX ");
  display.print(inboxPos + 1);
  display.print("/");
  display.print(total);

  display.setCursor(0, 16);
  display.print("from ");
  display.print(OTHER_NAME);

  display.setCursor(0, 30);
  if (inboxIsDrawing(inboxPos)) {
    display.print("A drawing for you ");
    display.write(3);
    display.setCursor(0, 52);
    display.print("A=next  B=open");
  } else {
    InboxItem& item = inbox[inboxMessageIndex(inboxPos)];
    if (item.kind == KIND_PING) {
      display.print("Thinking of you ");
      display.write(3);
    } else {
      display.print(item.text);
    }
    display.setCursor(0, 52);
    display.print("A=next  B=read");
  }
  present(false);
}

void drawWifiScreen() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print("=== WI-FI ===");

  display.setCursor(0, 11);
  if (WiFi.status() == WL_CONNECTED) {
    String ssid = WiFi.SSID();
    display.print("Net: ");
    display.print(ssid.substring(0, 15));
    display.setCursor(0, 20);
    String ip = WiFi.localIP().toString();
    display.print("IP:  ");
    display.print(ip);
  } else {
    display.print("Not connected");
  }

  display.setCursor(0, 29);
  display.print("Cloud: ");
  if (mqtt.connected()) {
    display.print("ok");
  } else {
    display.print("no");
    if (lastCloudError != 0) {
      display.print(" (");
      display.print(lastCloudError);
      display.print(")");
    }
  }

  display.setCursor(0, 42);
  if (wifiSel == 0) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  if (wifiConfirm) {
    display.print("B again = sure?");
  } else {
    display.print("Change network");
  }

  display.setCursor(0, 53);
  if (wifiSel == 1) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.print("< Back");
  present(true);
}

// ===========================================================================
// TIC-TAC-TOE, HANGMAN AND STATUS SCREENS
// ===========================================================================

// True when something in the Games menu is waiting for you
bool gamesNeedYou() {
  if (scoreNews) {
    return true;
  }
  if (tttSeq > 0 && tttMyTurn()) {
    return true;
  }
  if (hangHave && hangState == 0) {
    return true;
  }
  return false;
}

void drawTtt() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print("TIC TAC TOE");

  const int gx = 4;                   // the board starts here
  const int gy = 14;
  // two vertical and two horizontal lines make 9 squares of 15 x 15 pixels
  display.fillRect(gx + 15, gy, 1, 47, SSD1306_WHITE);
  display.fillRect(gx + 31, gy, 1, 47, SSD1306_WHITE);
  display.fillRect(gx, gy + 15, 47, 1, SSD1306_WHITE);
  display.fillRect(gx, gy + 31, 47, 1, SSD1306_WHITE);

  bool myTurn = tttMyTurn();
  for (int i = 0; i < 9; i++) {
    int left = gx + (i % 3) * 16;
    int top = gy + (i / 3) * 16;
    int cx = left + 7;                // the middle of the square
    int cy = top + 7;
    if (tttBoard[i] == 'X') {
      display.drawLine(cx - 4, cy - 4, cx + 4, cy + 4, SSD1306_WHITE);
      display.drawLine(cx - 4, cy + 4, cx + 4, cy - 4, SSD1306_WHITE);
    } else if (tttBoard[i] == 'O') {
      display.drawCircle(cx, cy, 5, SSD1306_WHITE);
    } else if (myTurn && tttCursor == i && ((millis() / 300) % 2 == 0)) {
      display.drawRect(left + 1, top + 1, 13, 13, SSD1306_WHITE);   // the blinking cursor
    }
  }

  int tx = 60;                        // the text column on the right (11 letters fit)
  if (tttResult == '.') {
    display.setCursor(tx, 14);
    display.print("You: ");
    display.print(tttSymbol(MY_SIDE));
    if (myTurn) {
      display.setCursor(tx, 26);
      display.print("Your turn");
      display.setCursor(tx, 40);
      if (tttCursor == 9) {
        display.print("> Exit");
      } else {
        display.print("  Exit");
      }
      display.setCursor(tx, 54);
      display.print("A:next B:ok");
    } else {
      display.setCursor(tx, 26);
      display.print("Waiting for");
      display.setCursor(tx, 36);
      printClipped(OTHER_NAME, 11);
      display.setCursor(tx, 54);
      display.print("A or B:back");
    }
  } else {
    display.setCursor(tx, 14);
    display.print("Game over");
    display.setCursor(tx, 26);
    if (tttResult == MY_SIDE) {
      display.print("You won!");
    } else if (tttResult == 'd') {
      display.print("Draw");
    } else {
      printClipped(OTHER_NAME, 6);
      display.print(" won");
    }
    display.setCursor(tx, 42);
    display.print("B: new game");
    display.setCursor(tx, 54);
    display.print("A: back");
  }
  present(true);
}

void handleTtt(bool aJust, bool bJust) {
  if (tttResult != '.') {
    // the game is over
    if (aJust) {
      screen = SCR_GAMELIST;
      return;
    }
    if (bJust) {
      if (tttNewGame()) {
        tttCursor = tttFirstCursor();
      } else {
        showToast("Not connected", 2500);
      }
    }
  } else if (tttMyTurn()) {
    // the cursor must stay on an empty square (the other device may have just played)
    if (tttCursor < 9 && tttBoard[tttCursor] != '.') {
      tttCursor = tttFirstCursor();
    }
    if (aJust) {
      // next empty square, after the last one comes "Exit"
      int c = tttCursor;
      for (int step = 0; step < 10; step++) {
        c = c + 1;
        if (c > 9) {
          c = 0;
        }
        if (c == 9 || tttBoard[c] == '.') {
          break;
        }
      }
      tttCursor = c;
    }
    if (bJust) {
      if (tttCursor == 9) {
        screen = SCR_GAMELIST;
        return;
      }
      if (tttPlace(tttCursor)) {
        tttCursor = tttFirstCursor();
      } else {
        showToast("Not connected", 2500);
      }
    }
  } else {
    // waiting for the other device: any button leaves (the game stays in the cloud)
    if (aJust || bJust) {
      screen = SCR_GAMELIST;
      return;
    }
  }
  drawTtt();
}

void drawHangNoWord() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print("HANGMAN");
  display.setCursor(0, 14);
  display.print("No word yet.");
  display.setCursor(0, 26);
  display.print("Ask ");
  printClipped(OTHER_NAME, 8);
  display.print(" to");
  display.setCursor(0, 36);
  display.print("send one from the");
  display.setCursor(0, 46);
  display.print("phone page.");
  display.setCursor(0, 56);
  display.print("A or B = back");
  present(true);
}

void drawHangman() {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print("HANGMAN");

  // the gallows, and one more part of the person for every wrong guess
  display.fillRect(2, 60, 26, 1, SSD1306_WHITE);                  // ground
  display.fillRect(8, 12, 1, 48, SSD1306_WHITE);                  // post
  display.fillRect(8, 12, 17, 1, SSD1306_WHITE);                  // beam
  display.fillRect(24, 12, 1, 6, SSD1306_WHITE);                  // rope
  if (hangWrong >= 1) {
    display.drawCircle(24, 22, 4, SSD1306_WHITE);                 // head
  }
  if (hangWrong >= 2) {
    display.fillRect(24, 27, 1, 13, SSD1306_WHITE);               // body
  }
  if (hangWrong >= 3) {
    display.drawLine(24, 30, 19, 36, SSD1306_WHITE);              // left arm
  }
  if (hangWrong >= 4) {
    display.drawLine(24, 30, 29, 36, SSD1306_WHITE);              // right arm
  }
  if (hangWrong >= 5) {
    display.drawLine(24, 40, 19, 50, SSD1306_WHITE);              // left leg
  }
  if (hangWrong >= 6) {
    display.drawLine(24, 40, 29, 50, SSD1306_WHITE);              // right leg
  }

  // the word: a line for every letter, the letter itself once it is guessed
  for (int i = 0; hangWord[i] != '\0'; i++) {
    int x = 38 + i * 8;
    char c = hangWord[i];
    display.fillRect(x, 21, 6, 1, SSD1306_WHITE);
    if (hangGuessed[c - 'A'] || hangState == 2) {
      display.setCursor(x, 12);
      display.print(c);
    }
  }

  // the wrong letters
  display.setCursor(38, 28);
  display.print("Wrong ");
  for (int i = 0; i < 26; i++) {
    if (hangGuessed[i] && !hangWordHas('A' + i)) {
      display.print((char)('A' + i));
    }
  }

  if (hangState == 0) {
    display.setCursor(38, 40);
    display.print("Pick <");
    if (hangSel == 26) {
      display.print("Exit");
    } else {
      display.print((char)('A' + hangSel));
    }
    display.print(">");
    display.setCursor(38, 54);
    display.print("A:next B:ok");
  } else if (hangState == 1) {
    display.setCursor(38, 40);
    display.print("You got it!");
    display.setCursor(38, 54);
    display.print("A or B:back");
  } else {
    display.setCursor(38, 40);
    display.print("Out of tries");
    display.setCursor(38, 54);
    display.print("A or B:back");
  }
  present(true);
}

void handleHangman(bool aJust, bool bJust) {
  static unsigned long aSince = 0;       // for holding A to scroll through the letters
  static unsigned long lastRepeat = 0;

  if (!hangHave) {
    if (aJust || bJust) {
      screen = SCR_GAMELIST;
      return;
    }
    drawHangNoWord();
    return;
  }

  if (hangState != 0) {
    // finished: the word is used up, a new one has to be sent
    if (aJust || bJust) {
      hangHave = false;
      screen = SCR_GAMELIST;
      return;
    }
    drawHangman();
    return;
  }

  if (aJust) {
    hangNextLetter();
    aSince = millis();
    lastRepeat = millis();
  } else if (btnADown && millis() - aSince > 450 && millis() - lastRepeat > 110) {
    hangNextLetter();                    // holding A scrolls quickly
    lastRepeat = millis();
  }
  if (bJust) {
    if (hangSel == 26) {
      screen = SCR_GAMELIST;
      return;
    }
    hangGuess(hangSel);
    if (hangState == 0) {
      hangNextLetter();                  // jump to the next letter that is still free
    }
  }
  drawHangman();
}

void handlePartnerStatus(bool aJust, bool bJust) {
  if (aJust) {
    pstatusSel = nextSel(pstatusSel, 2);
  }
  if (bJust) {
    if (pstatusSel == 0) {
      screen = SCR_STATUSMENU;
      statusSel = 0;
    } else {
      screen = SCR_MSGMENU;
    }
    return;
  }

  display.clearDisplay();
  display.setCursor(0, 0);
  display.print("== STATUS ==");
  display.setCursor(0, 12);
  printClipped(OTHER_NAME, 10);
  display.print(":");
  display.setCursor(0, 22);
  if (partnerStatus[0] != '\0') {
    display.print(partnerStatus);
  } else {
    display.print("(nothing yet)");
  }
  display.setCursor(0, 34);
  if (pstatusSel == 0) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.print("Set my status");
  display.setCursor(0, 44);
  if (pstatusSel == 1) {
    display.print("> ");
  } else {
    display.print("  ");
  }
  display.print("< Back");
  display.setCursor(0, 55);
  display.print("Me: ");
  if (myStatus[0] != '\0') {
    printClipped(myStatus, 17);
  } else {
    display.print("-");
  }
  present(true);
}

void handleStatusMenu(bool aJust, bool bJust) {
  int count = STATUS_COUNT + 2;
  if (aJust) {
    statusSel = nextSel(statusSel, count);
  }
  if (bJust) {
    if (statusSel < STATUS_COUNT) {
      if (sendStatus(statusChoices[statusSel])) {
        showToast("Status set", 2000);
      } else {
        showToast("Not connected", 2500);
      }
    } else if (statusSel == STATUS_COUNT) {
      if (sendStatus("")) {
        showToast("Status cleared", 2000);
      } else {
        showToast("Not connected", 2500);
      }
    }
    screen = SCR_PSTATUS;
    return;
  }

  for (int i = 0; i < STATUS_COUNT; i++) {
    strncpy(labels[i], statusChoices[i], 23);
    labels[i][23] = '\0';
  }
  strcpy(labels[STATUS_COUNT], "Clear status");
  strcpy(labels[STATUS_COUNT + 1], "< Back");
  drawList("= MY STATUS =", count, statusSel, false);
}

// Copy the received drawing onto the screen
void showReceivedDrawing(int backTo) {
  returnScreen = backTo;
  screen = SCR_VIEWDRAW;
  memcpy(display.getBuffer(), receivedDraw, 1024);
  display.display();
}

// ===========================================================================
// WI-FI SETUP PAGE (runs at start-up, then the device restarts)
// ===========================================================================
void showFourLines(const char* l1, const char* l2, const char* l3, const char* l4) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println(l1);
  display.setCursor(0, 16);
  display.println(l2);
  display.setCursor(0, 28);
  display.println(l3);
  display.setCursor(0, 44);
  display.println(l4);
  display.display();
}

void runWifiSetup() {
  save.setupRequested = 0;
  saveWrite();

  // The setup Wi-Fi is named after the device, for example "Alex-Setup"
  String portalName = String(MY_NAME) + "-Setup";
  showFourLines("WI-FI SETUP", "1. Join this Wi-Fi:", portalName.c_str(), "2. Pick your network");

  WiFiManager wm;
  wm.setConfigPortalTimeout(180);
  wm.startConfigPortal(portalName.c_str());

  ESP.restart();
}

// ===========================================================================
// STANDBY EYES, MOOD FACES AND FEELING ANIMATIONS
// ===========================================================================
const unsigned long IDLE_MS = 30000;      // idle time on the menu before the eyes come back

const int EYE_LEFT_X = 34;                // eye centres
const int EYE_RIGHT_X = 94;
const int EYE_Y = 22;
const int EYE_W = 32;
const int EYE_FULL_H = 32;                // height of an open eye
const int EYE_CLOSED_H = 4;               // height of a closed eye (a thin line)
const unsigned long BLINK_MS = 220;       // one blink, closing and opening

const int SMILE_X = 64;                   // middle of the mouth
const int SMILE_BOTTOM_Y = 54;            // lowest point of the normal smile

const unsigned long MOOD_MS = 45000;      // how long a mood face stays on the eyes
const unsigned long ANIM_MS = 8000;       // length of the heartbeat and hug animations
const unsigned long KISS_MS = 6000;       // length of the kiss animation

int eyesLookX = 0;                        // where the pupils look
int eyesLookY = 0;
unsigned long eyesNextLook = 0;
unsigned long eyesNextBlink = 0;
unsigned long eyesBlinkStart = 0;         // 0 = not blinking right now

void eyesEnter() {
  unsigned long now = millis();
  screen = SCR_EYES;
  eyesLookX = 0;
  eyesLookY = 0;
  eyesNextLook = now + 1500;
  eyesNextBlink = now + 2000;
  eyesBlinkStart = 0;
}

// A heart: two circles and a triangle. r is the radius of the two round parts.
void drawHeartShape(int cx, int cy, int r) {
  display.fillCircle(cx - r, cy, r, SSD1306_WHITE);
  display.fillCircle(cx + r, cy, r, SSD1306_WHITE);
  display.fillTriangle(cx - 2 * r, cy, cx + 2 * r, cy, cx, cy + 3 * r, SSD1306_WHITE);
}

// One eye: a white rounded shape with a dark pupil that has a little shine
void drawOneEye(int cx, int eyeH, int lookX, int lookY) {
  display.fillRoundRect(cx - EYE_W / 2, EYE_Y - eyeH / 2, EYE_W, eyeH, 10, SSD1306_WHITE);
  if (eyeH >= 24) {
    display.fillCircle(cx + lookX, EYE_Y + lookY, 7, SSD1306_BLACK);
    display.fillCircle(cx + lookX - 2, EYE_Y + lookY - 2, 2, SSD1306_WHITE);
  }
}

// A curved mouth. The further from the middle (x), the more the line bends.
// smile = true: the middle is the lowest point. smile = false (a frown): the middle is the highest.
void drawMouth(bool smile, int halfWidth, int divisor, int midY, int thickness) {
  for (int x = -halfWidth; x <= halfWidth; x++) {
    int bend = (x * x) / divisor;
    int y = midY + bend;
    if (smile) {
      y = midY - bend;
    }
    for (int k = 0; k < thickness; k++) {
      display.drawPixel(SMILE_X + x, y + k, SSD1306_WHITE);
    }
  }
}

// A happy eye: an arch, like ^
void drawHappyEye(int cx) {
  for (int x = -12; x <= 12; x++) {
    int y = (EYE_Y - 6) + (x * x) / 14;
    for (int k = 0; k < 3; k++) {
      display.drawPixel(cx + x, y + k, SSD1306_WHITE);
    }
  }
}

// A sleeping eye: a thick closed line
void drawSleepyEye(int cx) {
  display.fillRoundRect(cx - 14, EYE_Y, 28, 4, 2, SSD1306_WHITE);
}

// The little z and Z next to a sleeping face
void drawZs(unsigned long now) {
  display.setTextSize(1);
  display.setCursor(108, 28);
  display.print("z");
  if ((now / 700) % 2 == 1) {
    display.setTextSize(2);
    display.setCursor(114, 6);
    display.print("Z");
    display.setTextSize(1);
  }
}

void drawEyes() {
  unsigned long now = millis();

  // Look somewhere new every 1.2 to 3 seconds
  if (now >= eyesNextLook) {
    eyesLookX = random(-1, 2) * 6;        // -6, 0 or 6
    eyesLookY = random(-1, 2) * 3;        // -3, 0 or 3
    eyesNextLook = now + random(1200, 3000);
  }

  // Time for a blink?
  if (eyesBlinkStart == 0 && now >= eyesNextBlink) {
    eyesBlinkStart = now;
  }

  // The eye height shrinks to the closed height and grows back during one blink
  int eyeH = EYE_FULL_H;
  if (eyesBlinkStart != 0) {
    int t = (int)(now - eyesBlinkStart);
    int half = (int)(BLINK_MS / 2);
    int range = EYE_FULL_H - EYE_CLOSED_H;
    if (t >= (int)BLINK_MS) {
      eyesBlinkStart = 0;
      eyesNextBlink = now + random(2000, 6000);
    } else if (t < half) {
      eyeH = EYE_FULL_H - (range * t) / half;
    } else {
      eyeH = EYE_CLOSED_H + (range * (t - half)) / half;
    }
  }

  // Did the other person send a mood? Then it shows for a while.
  int mood = 0;
  if ((long)(moodUntil - now) > 0) {
    mood = moodType;
  }

  display.clearDisplay();

  if (mood == FEEL_HAPPY) {
    drawHappyEye(EYE_LEFT_X);
    drawHappyEye(EYE_RIGHT_X);
    drawMouth(true, 22, 40, 54, 3);
  } else if (mood == FEEL_SAD) {
    drawOneEye(EYE_LEFT_X, eyeH, 0, 4);                 // looking down
    drawOneEye(EYE_RIGHT_X, eyeH, 0, 4);
    drawMouth(false, 18, 45, 48, 2);
    int tearY = EYE_Y + 20 + (int)((now / 100) % 14);   // a tear falls from the right eye
    display.fillCircle(EYE_RIGHT_X + 8, tearY, 2, SSD1306_WHITE);
  } else if (mood == FEEL_SLEEPY) {
    drawSleepyEye(EYE_LEFT_X);
    drawSleepyEye(EYE_RIGHT_X);
    display.drawCircle(SMILE_X, 50, 3, SSD1306_WHITE);
    drawZs(now);
  } else {
    drawOneEye(EYE_LEFT_X, eyeH, eyesLookX, eyesLookY);
    drawOneEye(EYE_RIGHT_X, eyeH, eyesLookX, eyesLookY);
    drawMouth(true, 18, 45, SMILE_BOTTOM_Y, 2);
  }
  // A small heart in the corner when the other device is on
  if (mqtt.connected() && partnerOnline) {
    display.drawBitmap(120, 0, heartBitmap, 7, 6, SSD1306_WHITE);
  }
  display.display();
}

void handleEyes(bool aJust, bool bJust) {
  if (aJust || bJust) {
    screen = SCR_MENU;     // this press only wakes the device, it does not select anything
    return;
  }
  drawEyes();
}

// ---- Feelings that arrive from the other device ----

// "from Name" in the middle of the bottom line
void drawFromLine() {
  char buf[32];
  snprintf(buf, sizeof(buf), "from %s", OTHER_NAME);
  int w = strlen(buf) * 6;
  display.setCursor((128 - w) / 2, 56);
  display.print(buf);
}

// A big heart that beats "lub-dub", and the LED beats with it
void drawHeartbeatAnim(unsigned long t) {
  int phase = (int)(t % 900);               // one heartbeat takes 900 ms
  int r = 10;
  if (phase < 110) {
    r = 13;                                 // first beat
  } else if (phase < 220) {
    r = 10;
  } else if (phase < 330) {
    r = 12;                                 // second, smaller beat
  }
  heartbeatLedOn = (phase < 110) || (phase >= 220 && phase < 330);

  display.clearDisplay();
  drawHeartShape(64, 14, r);
  drawFromLine();
  display.display();
}

// One little person. dir = 1 means the other person is on the right, -1 on the left.
void drawPerson(int cx, int dir, bool hugging, int otherX) {
  display.drawCircle(cx, 18, 6, SSD1306_WHITE);           // head
  display.drawLine(cx, 24, cx, 42, SSD1306_WHITE);        // body
  display.drawLine(cx, 42, cx - 6, 54, SSD1306_WHITE);    // legs
  display.drawLine(cx, 42, cx + 6, 54, SSD1306_WHITE);
  if (hugging) {
    display.drawLine(cx, 29, otherX, 33, SSD1306_WHITE);  // arm around the other person
  } else {
    display.drawLine(cx, 29, cx + dir * 8, 38, SSD1306_WHITE);   // arm held open
  }
}

// Two people walk towards each other and hug, little hearts float up
void drawHugAnim(unsigned long t) {
  int xL = 24;
  int xR = 104;
  bool hugging = false;
  if (t < 2500) {
    int step = (int)((t * 30) / 2500);      // 0 to 30 pixels
    xL = 24 + step;
    xR = 104 - step;
  } else {
    xL = 54;
    xR = 74;
    hugging = true;
  }

  display.clearDisplay();
  drawPerson(xL, 1, hugging, xR);
  drawPerson(xR, -1, hugging, xL);
  if (hugging) {
    for (int i = 0; i < 3; i++) {
      int rise = (int)((((t - 2500) / 50) + i * 8) % 26);  // 0 to 25
      display.drawBitmap(61, 26 - rise, heartBitmap, 7, 6, SSD1306_WHITE);
    }
  }
  drawFromLine();
  display.display();
}

// A big "MWAH" with hearts flying up on both sides
void drawKissAnim(unsigned long t) {
  display.clearDisplay();
  display.setTextSize(3);
  display.setCursor(28, 14);
  display.print("MWAH");
  display.setTextSize(1);
  for (int i = 0; i < 4; i++) {
    int rise = (int)(((t / 30) + i * 13) % 50);
    int x = 6 + i * 12;
    if (i >= 2) {
      x = 104 + (i - 2) * 12;
    }
    display.drawBitmap(x, 56 - rise, heartBitmap, 7, 6, SSD1306_WHITE);
  }
  drawFromLine();
  display.display();
}

// Start showing a feeling. Moods change the eyes, the others play an animation.
void feelingPlay(int code) {
  if (code == FEEL_HAPPY || code == FEEL_SAD || code == FEEL_SLEEPY) {
    moodType = code;
    moodStart = millis();
    moodUntil = millis() + MOOD_MS;
    return;                           // stay on the eyes, they change face
  }
  playingFeeling = code;
  feelingStart = millis();
  heartbeatLedOn = false;
  screen = SCR_FEELPLAY;
}

// Called every loop: when the eyes are showing and nothing else is playing,
// show the oldest waiting feeling
void playQueuedFeeling() {
  // A feeling is shown when the eyes are on screen, or when I am only looking at a
  // menu. It waits while I play a game, draw, or read something.
  bool calmScreen = (screen == SCR_EYES || screen == SCR_MENU || screen == SCR_MSGMENU ||
                     screen == SCR_FEELMENU || screen == SCR_GAMELIST || screen == SCR_CLOCKS);
  if (feelQueueCount == 0 || !calmScreen) {
    return;
  }
  if (millis() < feelingGapUntil) {
    return;                           // a short pause after an animation
  }
  if (millis() < moodUntil && millis() - moodStart < MOOD_MIN_MS) {
    return;                           // a mood face needs a few seconds before the next one
  }
  int code = feelQueue[0];
  for (int i = 1; i < feelQueueCount; i++) {
    feelQueue[i - 1] = feelQueue[i];
  }
  feelQueueCount = feelQueueCount - 1;
  if (screen != SCR_EYES && (code == FEEL_HAPPY || code == FEEL_SAD || code == FEEL_SLEEPY)) {
    eyesEnter();                      // a mood face needs the eyes
  }
  feelingPlay(code);
}

void handleFeelPlay(bool aJust, bool bJust) {
  if (aJust || bJust) {
    heartbeatLedOn = false;
    screen = SCR_MENU;                // a button press ends the animation
    return;
  }

  unsigned long t = millis() - feelingStart;
  unsigned long duration = ANIM_MS;
  if (playingFeeling == FEEL_KISS) {
    duration = KISS_MS;
  }
  if (t >= duration) {
    heartbeatLedOn = false;
    feelingGapUntil = millis() + 1000;   // one second of eyes before the next feeling
    eyesEnter();                      // back to the eyes
    return;
  }

  if (playingFeeling == FEEL_HEARTBEAT) {
    drawHeartbeatAnim(t);
  } else if (playingFeeling == FEEL_HUG) {
    drawHugAnim(t);
  } else {
    drawKissAnim(t);
  }
}

// The menu where you choose which feeling to send
void handleFeelMenu(bool aJust, bool bJust) {
  if (aJust) {
    feelSel = nextSel(feelSel, 7);
  }
  if (bJust) {
    if (feelSel == 6) {
      screen = SCR_MSGMENU;
      return;
    }
    if (sendFeeling(feelSel + 1)) {   // the list position + 1 is the feeling number
      showToast("Sent!", 2000);
    } else {
      showToast("Not connected", 2500);
    }
  }

  strcpy(labels[0], "Heartbeat");
  strcpy(labels[1], "Hug");
  strcpy(labels[2], "Kiss");
  strcpy(labels[3], "Happy face");
  strcpy(labels[4], "Sad face");
  strcpy(labels[5], "Sleepy face");
  strcpy(labels[6], "< Back");
  drawList("= SEND A FEELING =", 7, feelSel, false);
}


// ===========================================================================
// SCREEN HANDLERS (one per screen)
// ===========================================================================
void handleMenu(bool aJust, bool bJust) {
  if (aJust) {
    menuSel = nextSel(menuSel, 6);
  }
  if (bJust) {
    if (menuSel == 0) {
      screen = SCR_DRAW;
      padEnter();
    } else if (menuSel == 1) {
      canvasEnter();
    } else if (menuSel == 2) {
      screen = SCR_GAMELIST;
      gameSel = 0;
    } else if (menuSel == 3) {
      screen = SCR_MSGMENU;
      msgSel = 0;
    } else if (menuSel == 4) {
      screen = SCR_CLOCKS;
    } else {
      screen = SCR_WIFI;
      wifiSel = 0;
      wifiConfirm = false;
    }
    return;
  }

  strcpy(labels[0], "Draw pad");
  strcpy(labels[1], "Canvas");
  if (gamesNeedYou()) {
    strcpy(labels[2], "Games *");
  } else {
    strcpy(labels[2], "Games");
  }
  int unread = inboxTotal();
  if (unread > 0) {
    snprintf(labels[3], 24, "Messages (%d)", unread);
  } else {
    strcpy(labels[3], "Messages");
  }
  strcpy(labels[4], "Clocks");
  strcpy(labels[5], "Wi-Fi");
  drawList("=== MENU ===", 6, menuSel, true);
}

void handleDraw(bool aJust, bool bJust) {
  if (aJust) {
    padSend();
  }
  if (bJust) {
    screen = SCR_MENU;
    if (padStarted) {
      padSocket.broadcastTXT("DRAW,0");
    }
    return;
  }
  if (padDirty && (millis() - lastRender >= 20)) {
    display.display();
    padDirty = false;
    lastRender = millis();
  }
}

void openScores() {
  if (partnerDino >= 0) {
    save.seenDino = partnerDino;
  }
  if (partnerSnake >= 0) {
    save.seenSnake = partnerSnake;
  }
  if (partnerFlappy >= 0) {
    save.seenFlappy = partnerFlappy;
  }
  scoreNews = false;
  saveWrite();
  screen = SCR_SCORES;
}

void handleGameList(bool aJust, bool bJust) {
  if (aJust) {
    gameSel = nextSel(gameSel, 7);
  }
  if (bJust) {
    if (gameSel == 0) {
      screen = SCR_DINO;
      paused = false;
      dinoReset();
    } else if (gameSel == 1) {
      screen = SCR_SNAKE;
      paused = false;
      snakeReset();
    } else if (gameSel == 2) {
      screen = SCR_FLAPPY;
      paused = false;
      flappyReset();
    } else if (gameSel == 3) {
      screen = SCR_TTT;
      tttCursor = tttFirstCursor();
    } else if (gameSel == 4) {
      screen = SCR_HANG;
      if (hangState == 0 && hangSel < 26 && hangGuessed[hangSel]) {
        hangNextLetter();
      }
    } else if (gameSel == 5) {
      openScores();
    } else {
      screen = SCR_MENU;
    }
    return;
  }

  strcpy(labels[0], "Dino");
  strcpy(labels[1], "Snake");
  strcpy(labels[2], "Flappy bird");
  if (tttSeq > 0 && tttMyTurn()) {
    strcpy(labels[3], "Tic-tac-toe *");
  } else {
    strcpy(labels[3], "Tic-tac-toe");
  }
  if (hangHave && hangState == 0) {
    strcpy(labels[4], "Hangman *");
  } else {
    strcpy(labels[4], "Hangman");
  }
  if (scoreNews) {
    strcpy(labels[5], "Scores *");
  } else {
    strcpy(labels[5], "Scores");
  }
  strcpy(labels[6], "< Back");
  drawList("=== GAMES ===", 7, gameSel, true);
}

void handleScores(bool aJust, bool bJust) {
  if (aJust || bJust) {
    screen = SCR_GAMELIST;
    return;
  }
  drawScores();
}

void handleClocks(bool aJust, bool bJust) {
  if (aJust || bJust) {
    screen = SCR_MENU;
    return;
  }
  drawClocks();
}

// Runs one frame of Dino or Snake, including pause and game over
void handleGame(bool aDown, bool bDown, bool aJust, bool bJust) {
  bool isDino = (screen == SCR_DINO);
  bool isFlappy = (screen == SCR_FLAPPY);

  if (paused) {
    if (aJust) {
      if (pauseSelected == 0) {
        pauseSelected = 1;
      } else {
        pauseSelected = 0;
      }
    }
    if (bJust) {
      paused = false;
      if (pauseSelected == 1) {
        screen = SCR_GAMELIST;
        return;
      }
    }
    drawPauseMenu();
    return;
  }

  if (gameOver) {
    bool inputReady = (millis() - gameOverAt > GAMEOVER_DELAY_MS);
    if (inputReady) {
      if (aJust) {
        if (gameOverSelected == 0) {
          gameOverSelected = 1;
        } else {
          gameOverSelected = 0;
        }
      }
      if (bJust) {
        if (gameOverSelected == 0) {
          if (isDino) {
            dinoReset();
          } else if (isFlappy) {
            flappyReset();
          } else {
            snakeReset();
          }
        } else {
          screen = SCR_GAMELIST;
          return;
        }
      }
    }
    if (isDino) {
      drawGameOver(save.myDino);
    } else if (isFlappy) {
      drawGameOver(save.myFlappy);
    } else {
      drawGameOver(save.mySnake);
    }
    return;
  }

  // The game is running: hold both buttons to pause
  int barWidth = 0;
  if (aDown && bDown) {
    if (bothHeldSince == 0) {
      bothHeldSince = millis();
    }
    unsigned long held = millis() - bothHeldSince;
    barWidth = held * 128 / HOLD_MS;
    if (held >= HOLD_MS) {
      paused = true;
      pauseSelected = 0;
      bothHeldSince = 0;
      barWidth = 0;
    }
  } else {
    bothHeldSince = 0;
  }

  if (isDino) {
    bool jump = (aJust || bJust);
    dinoUpdate(jump);
    dinoDraw(barWidth);
  } else if (isFlappy) {
    bool flap = (aJust || bJust);
    flappyUpdate(flap);
    flappyDraw(barWidth);
  } else {
    // Pressing both buttons together (to pause) must not count as a turn
    bool turnLeft = (aJust && !bDown);
    bool turnRight = (bJust && !aDown);
    snakeUpdate(turnLeft, turnRight);
    snakeDraw(barWidth);
  }
}

void handleMessageMenu(bool aJust, bool bJust) {
  if (aJust) {
    msgSel = nextSel(msgSel, 7);
  }
  if (bJust) {
    if (msgSel == 0) {
      screen = SCR_FEELMENU;
      feelSel = 0;
      return;
    } else if (msgSel == 1) {
      // "Thinking of you": the LED on the other device lights up for a while
      if (sendPing()) {
        ledOnUntil = millis() + 300;          // a short flash here: it was sent
        showToast("Sent!", 2000);
      } else {
        showToast("Not connected", 2500);
      }
    } else if (msgSel == 2) {
      screen = SCR_PRESETS;
      presetSel = 0;
      return;
    } else if (msgSel == 3) {
      screen = SCR_INBOX;
      inboxPos = 0;
      return;
    } else if (msgSel == 4) {
      if (haveAnyDrawing) {
        showReceivedDrawing(SCR_MSGMENU);
        return;
      }
      showToast("No drawing yet", 2000);
    } else if (msgSel == 5) {
      screen = SCR_PSTATUS;
      pstatusSel = 0;
      return;
    } else {
      screen = SCR_MENU;
      return;
    }
  }

  strcpy(labels[0], "Send a feeling");
  strcpy(labels[1], "Thinking of you");
  strcpy(labels[2], "Send message");
  int unread = inboxTotal();
  if (unread > 0) {
    snprintf(labels[3], 24, "Inbox (%d)", unread);
  } else {
    strcpy(labels[3], "Inbox");
  }
  strcpy(labels[4], "Last drawing");
  strcpy(labels[5], "Status");
  strcpy(labels[6], "< Back");
  drawList("== MESSAGES ==", 7, msgSel, true);
}

void handlePresets(bool aJust, bool bJust) {
  if (aJust) {
    presetSel = nextSel(presetSel, PRESET_COUNT + 1);
  }
  if (bJust) {
    if (presetSel == PRESET_COUNT) {
      screen = SCR_MSGMENU;
      return;
    }
    if (sendText(presetTexts[presetSel])) {
      showToast("Sent!", 2000);
    } else {
      showToast("Not connected", 2500);
    }
    screen = SCR_MSGMENU;
    return;
  }

  for (int i = 0; i < PRESET_COUNT; i++) {
    strncpy(labels[i], presetTexts[i], 23);
    labels[i][23] = '\0';
  }
  strcpy(labels[PRESET_COUNT], "< Back");
  drawList("= SEND MESSAGE =", PRESET_COUNT + 1, presetSel, false);
}

void handleInbox(bool aJust, bool bJust) {
  int total = inboxTotal();

  if (total == 0) {
    if (aJust || bJust) {
      screen = SCR_MSGMENU;
      return;
    }
    drawInbox();
    return;
  }

  if (inboxPos >= total) {
    inboxPos = 0;
  }

  if (aJust) {
    inboxPos = inboxPos + 1;
    if (inboxPos >= total) {
      inboxPos = 0;
    }
  }

  if (bJust) {
    if (inboxIsDrawing(inboxPos)) {
      hasDrawing = false;
      showReceivedDrawing(SCR_INBOX);
      return;
    }
    inboxRemoveAt(inboxMessageIndex(inboxPos));
    if (inboxPos >= inboxTotal()) {
      inboxPos = inboxTotal() - 1;
    }
    if (inboxPos < 0) {
      inboxPos = 0;
    }
  }
  drawInbox();
}

void handleViewDrawing(bool aJust, bool bJust) {
  // The picture is already on the screen, so nothing to redraw
  if (aJust || bJust) {
    screen = returnScreen;
    inboxPos = 0;
  }
}

void handleWifiScreen(bool aJust, bool bJust) {
  if (wifiConfirm && (millis() - wifiConfirmAt > 5000)) {
    wifiConfirm = false;
  }

  if (aJust) {
    wifiSel = nextSel(wifiSel, 2);
    wifiConfirm = false;
  }
  if (bJust) {
    if (wifiSel == 1) {
      screen = SCR_MENU;
      return;
    }
    if (!wifiConfirm) {
      wifiConfirm = true;
      wifiConfirmAt = millis();
    } else {
      save.setupRequested = 1;
      saveWrite();
      display.clearDisplay();
      display.setCursor(0, 20);
      display.println("Restarting...");
      display.display();
      delay(500);
      ESP.restart();
    }
  }
  drawWifiScreen();
}

// ===========================================================================
// LED: solid for a light message, short blink while something is unread
// ===========================================================================
void updateLed() {
  unsigned long now = millis();
  bool on = false;

  if ((long)(ledOnUntil - now) > 0) {
    on = true;
  } else if (heartbeatLedOn) {
    on = true;
  } else if (ledBlinkStart != 0) {
    unsigned long t = now - ledBlinkStart;    // time since the notification
    if (t < 150) {
      on = true;                              // first blink
    } else if (t < 300) {
      on = false;                             // short pause
    } else if (t < 450) {
      on = true;                              // second blink
    } else {
      ledBlinkStart = 0;                      // done
    }
  }

  if (on) {
    digitalWrite(LED_PIN, HIGH);
  } else {
    digitalWrite(LED_PIN, LOW);
  }
}

// ===========================================================================
// SETUP AND LOOP
// ===========================================================================
void showBoot(const char* line2) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.print(MY_NAME);
  display.println("'s device");
  display.setCursor(0, 20);
  display.println(line2);
  display.display();
}

void setup() {
  Serial.begin(115200);
  Serial.print("Free memory at start: ");
  Serial.println(ESP.getFreeHeap());

  pinMode(BTN_A, INPUT_PULLUP);
  pinMode(BTN_B, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  Wire.begin(4, 5);                 // SDA = GPIO4 (D2), SCL = GPIO5 (D1)
  Wire.setClock(400000);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("OLED not found - check wiring");
    while (true) {
      delay(1000);
    }
  }
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  saveLoad();
  presetLoad();
  cloudLoad();
  buildTopics();
  showBoot("Starting...");

  WiFi.mode(WIFI_STA);

  // First start (no saved network) or "Change network" was chosen: setup page
  if (save.setupRequested == 1 || WiFi.SSID().length() == 0) {
    runWifiSetup();                 // restarts the device when done
  }

  showBoot("Connecting Wi-Fi...");
  WiFi.begin();                     // use the saved network
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
  }

  net.setInsecure();                // encrypted, but the broker's certificate is not checked
  mqtt.begin(cloudHost, cloudPort, net);
  mqtt.setOptions(30, false, 5000); // keep-alive 30 s, keep my session, timeout 5 s
  mqtt.onMessageAdvanced(onMqttMessage);

  if (WiFi.status() == WL_CONNECTED) {
    showBoot("Connecting cloud...");
    Serial.print("Free memory before the cloud: ");
    Serial.println(ESP.getFreeHeap());
    mqttTryConnect();
  }

  lastActivity = millis();
  eyesEnter();                      // start on the eyes, a button press opens the menu
}

void loop() {
  // 1. Buttons (pressed = LOW) and "just pressed"
  bool aDown = (digitalRead(BTN_A) == LOW);
  bool bDown = (digitalRead(BTN_B) == LOW);
  bool aJust = (aDown && !aWasDown);
  bool bJust = (bDown && !bWasDown);
  btnADown = aDown;

  if (aJust || bJust) {
    lastActivity = millis();
  }

  // 2. Network work
  mqtt.loop();
  if (!padStarted && WiFi.status() == WL_CONNECTED) {
    webStart();                     // phone page, messages editor and updates
  }
  if (!timeStarted && WiFi.status() == WL_CONNECTED) {
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");   // ask the internet for the time
    timeStarted = true;
  }
  if (padStarted) {
    padServer.handleClient();
    padSocket.loop();
    MDNS.update();
  }
  if (restartAt != 0 && millis() > restartAt) {
    ESP.restart();                  // the new version was installed
  }
  if (otaBusy) {
    delay(5);                       // an update is running: leave the screen alone
    return;
  }

  // Reconnect to the cloud, but never in the middle of a game or while drawing
  bool canBlock = (!inGameplay()) && (screen != SCR_DRAW) && (screen != SCR_CANVAS);
  unsigned long retryEvery = MQTT_RETRY_MS;
  if (millis() < MQTT_FAST_PHASE_MS) {
    retryEvery = MQTT_RETRY_FAST_MS;
  }
  if (canBlock && !mqtt.connected() && WiFi.status() == WL_CONNECTED
      && (millis() - lastMqttTry > retryEvery)) {
    mqttTryConnect();
  }

  updateLed();
  canvasMaintain();                 // saves a changed shared canvas to the cloud

  // Standby: after a while on the menu, the eyes appear
  if (screen == SCR_MENU && !toastActive() && (millis() - lastActivity > IDLE_MS)) {
    eyesEnter();
  }

  // A feeling from the other device is shown when the eyes are on screen
  playQueuedFeeling();

  // 3. The current screen
  if (screen == SCR_MENU) {
    handleMenu(aJust, bJust);
  } else if (screen == SCR_DRAW) {
    handleDraw(aJust, bJust);
  } else if (screen == SCR_GAMELIST) {
    handleGameList(aJust, bJust);
  } else if (screen == SCR_DINO || screen == SCR_SNAKE || screen == SCR_FLAPPY) {
    handleGame(aDown, bDown, aJust, bJust);
  } else if (screen == SCR_SCORES) {
    handleScores(aJust, bJust);
  } else if (screen == SCR_MSGMENU) {
    handleMessageMenu(aJust, bJust);
  } else if (screen == SCR_PRESETS) {
    handlePresets(aJust, bJust);
  } else if (screen == SCR_INBOX) {
    handleInbox(aJust, bJust);
  } else if (screen == SCR_VIEWDRAW) {
    handleViewDrawing(aJust, bJust);
  } else if (screen == SCR_WIFI) {
    handleWifiScreen(aJust, bJust);
  } else if (screen == SCR_EYES) {
    handleEyes(aJust, bJust);
  } else if (screen == SCR_FEELMENU) {
    handleFeelMenu(aJust, bJust);
  } else if (screen == SCR_FEELPLAY) {
    handleFeelPlay(aJust, bJust);
  } else if (screen == SCR_CLOCKS) {
    handleClocks(aJust, bJust);
  } else if (screen == SCR_TTT) {
    handleTtt(aJust, bJust);
  } else if (screen == SCR_HANG) {
    handleHangman(aJust, bJust);
  } else if (screen == SCR_CANVAS) {
    handleCanvas(aJust, bJust);
  } else if (screen == SCR_PSTATUS) {
    handlePartnerStatus(aJust, bJust);
  } else if (screen == SCR_STATUSMENU) {
    handleStatusMenu(aJust, bJust);
  }

  // 4. Remember the buttons for the next loop
  aWasDown = aDown;
  bWasDown = bDown;

  if (screen == SCR_DRAW) {
    delay(2);                       // keep drawing responsive
  } else {
    delay(20);                      // also hides button bounce
  }
}