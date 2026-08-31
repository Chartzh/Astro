/*
 * ============================================================
 *  ASTRO M1 — WEB EDITION (Animated AI Eyes + OTA + Beacon LED)
 *  Board  : ESP32-S3 Super Mini (4MB Flash, 2MB PSRAM)
 *  OLED   : SSD1306 128x64 I2C — SDA=GPIO8, SCL=GPIO9, addr 0x3C
 *  Beacon : LED COB / Filament pada PIN 10
 * ============================================================
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "secrets.h"
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoOTA.h>
#include <vector>

#define OLED_SDA 8
#define OLED_SCL 9
#define BTN_PIN  0        
#define LED_BEACON_PIN 10 

#define SCREEN_W 128
#define SCREEN_H 64
#define CHARS_PER_LINE 21
#define LINES_PER_PAGE 7
#define PAGE_DELAY_MS 3500

Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);
WebServer server(80);

// ============== OTA SUPPORT ==============
bool otaInProgress = false;

void drawOtaScreen(const char* message, int progressPercent = -1) {
  display.clearDisplay();
  if (progressPercent >= 0) {
    int barX = 20, barY = 30, barWidth = 88, barHeight = 10;
    display.drawRect(barX, barY, barWidth, barHeight, SSD1306_WHITE);
    int fillWidth = (barWidth * progressPercent) / 100;
    if (fillWidth > 0) {
      display.fillRect(barX + 1, barY + 1, fillWidth - 2, barHeight - 2, SSD1306_WHITE);
    }
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.print("OTA UPDATE...");
    display.setCursor(0, 14);
    display.printf("Progress: %d%%", progressPercent);
  } else {
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 20);
    display.println(message);
  }
  display.display();
}

void onOtaStart() {
  otaInProgress = true;
  Serial.println("OTA dimulai...");
  drawOtaScreen("Memulai Update...");
}

void onOtaEnd() {
  Serial.println("OTA Selesai!");
  drawOtaScreen("Success! Reboot...", 100);
  delay(1000);
}

void onOtaProgress(unsigned int progress, unsigned int total) {
  unsigned int progressPercent = (progress * 100) / total;
  static int lastPercent = -1;
  if (progressPercent - lastPercent >= 5 || progressPercent == 100) {
    lastPercent = progressPercent;
    drawOtaScreen("Uploading...", progressPercent);
  }
}

void onOtaError(ota_error_t error) {
  Serial.printf("OTA Error[%u]\n", error);
  drawOtaScreen("OTA ERROR!");
  delay(2000);
  otaInProgress = false;
}

// ============== STATE & ANIMATION SYSTEM ==============
String persona = "Kamu adalah Astro, asisten AI kecil di meja pemilikmu. Jawab santai dalam Bahasa Indonesia, maksimal 40 kata, polos tanpa markdown.";

struct QA { String q; String a; };
std::vector<QA> historyLog;
const size_t HISTORY_MAX = 5;

enum OledState { ST_IDLE, ST_BUSY, ST_SHOWING, ST_HAPPY };
OledState oledState = ST_IDLE;
std::vector<String> answerLines;
int currentPage = 0;
unsigned long pageTimer = 0;

unsigned long blinkTimer = 0;
unsigned long glanceTimer = 0;
unsigned long happyTimer = 0;
bool blinkState = false;
int glanceDirection = 0; 
int eyeGlanceOffset = 0;
int beaconStep = 0;

const unsigned long BLINK_INTERVAL_MIN = 2500;
const unsigned long BLINK_INTERVAL_MAX = 6000;
const unsigned long GLANCE_INTERVAL     = 3500;
const unsigned long GLANCE_DURATION     = 1800;
const unsigned long HAPPY_DURATION      = 1200;

// Proporsi mata & mulut yang telah disesuaikan
const int EYE_BASE_WIDTH    = 22;       
const int EYE_BASE_HEIGHT   = 28;      
const int EYE_CORNER_RADIUS = 10;    
const int EYE_DISTANCE      = 50;         
const int EYE_Y             = 24;                
const int GLANCE_MAX_OFFSET = 7;     

void updateBeaconLED() {
  unsigned long now = millis();
  static unsigned long lastStepTime = 0;

  switch (beaconStep) {
    case 0:
      digitalWrite(LED_BEACON_PIN, HIGH);
      if (now - lastStepTime >= 50) { lastStepTime = now; beaconStep = 1; }
      break;
    case 1:
      digitalWrite(LED_BEACON_PIN, LOW);
      if (now - lastStepTime >= 80) { lastStepTime = now; beaconStep = 2; }
      break;
    case 2:
      digitalWrite(LED_BEACON_PIN, HIGH);
      if (now - lastStepTime >= 50) { lastStepTime = now; beaconStep = 3; }
      break;
    case 3:
      digitalWrite(LED_BEACON_PIN, LOW);
      if (now - lastStepTime >= 1200) { lastStepTime = now; beaconStep = 0; }
      break;
  }
}

// Fungsi menggambar mulut senyum dengan dukungan penebalan piksel (thickness)
void drawMouth(int centerX, int centerY, int width, int curvature, int thickness) {
  int halfW = width / 2;
  for (int x = -halfW; x <= halfW; x++) {
    int yOffset = -(x * x * curvature) / (halfW * halfW);
    int pixelY = centerY + yOffset;
    for (int t = 0; t < thickness; t++) {
      display.drawPixel(centerX + x, pixelY + t, SSD1306_WHITE);
    }
  }
}

void drawRobotEyes(int eyeWidth, int eyeHeight, int xOffset, int yOffset, int cornerRadius, bool showMouth = true) {
  int glanceX = 0, glanceY = 0;
  if (glanceDirection == 1) glanceX = -eyeGlanceOffset;      
  else if (glanceDirection == 2) glanceX = eyeGlanceOffset;  
  else if (glanceDirection == 3) glanceY = eyeGlanceOffset;  

  int totalXOffset = xOffset + glanceX;
  int totalYOffset = yOffset + glanceY;

  int rightEyeX = 64 + (EYE_DISTANCE / 2) - (eyeWidth / 2) + totalXOffset;
  int leftEyeX  = 64 - (EYE_DISTANCE / 2) - (eyeWidth / 2) + totalXOffset;
  
  int currentHeight = blinkState ? 2 : eyeHeight;
  int currentY = blinkState ? (EYE_Y + totalYOffset) : (EYE_Y - (eyeHeight / 2) + totalYOffset);
  int radius = blinkState ? 1 : cornerRadius;

  display.fillRoundRect(rightEyeX, currentY, eyeWidth, currentHeight, radius, SSD1306_WHITE);
  display.fillRoundRect(leftEyeX,  currentY, eyeWidth, currentHeight, radius, SSD1306_WHITE);

  if (showMouth && !blinkState) {
    int mouthY = EYE_Y + (eyeHeight / 2) + 1 + totalYOffset; // MOUTH_Y_OFFSET = 1
    // Lebar 14, Lengkung 3, Tebal 4
    drawMouth(64 + totalXOffset, mouthY, 14, 3, 4); 
  }
}

void updateEyeAnimation() {
  unsigned long now = millis();

  static unsigned long nextBlinkTime = 3000;
  if (now - blinkTimer >= nextBlinkTime) {
    blinkTimer = now;
    blinkState = true;
    nextBlinkTime = random(BLINK_INTERVAL_MIN, BLINK_INTERVAL_MAX);
  }
  if (blinkState && (now - blinkTimer > 140)) {
    blinkState = false;
  }

  if (now - glanceTimer >= GLANCE_INTERVAL) {
    glanceTimer = now;
    glanceDirection = random(0, 4); 
    eyeGlanceOffset = GLANCE_MAX_OFFSET;
  }
  if (glanceDirection != 0 && (now - glanceTimer >= GLANCE_DURATION)) {
    glanceDirection = 0;
    eyeGlanceOffset = 0;
  }
}

void drawIdleState() {
  display.clearDisplay();
  updateEyeAnimation();

  int breatheHeight = EYE_BASE_HEIGHT + map(sin(millis() / 400.0) * 100, -100, 100, -2, 2);
  drawRobotEyes(EYE_BASE_WIDTH, breatheHeight, 0, 0, EYE_CORNER_RADIUS, true);

  display.display();
}

void drawBusyState() {
  display.clearDisplay();

  int squishW = EYE_BASE_WIDTH + map(sin(millis() / 150.0) * 100, -100, 100, -3, 3);
  int squishH = 14 + map(cos(millis() / 150.0) * 100, -100, 100, -2, 2);
  
  drawRobotEyes(squishW, max(6, squishH), 0, -10, 6, false);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.print("Astro mikir...");

  int barCenter = 64;
  int pulseW = map(sin(millis() / 120.0) * 100, -100, 100, 8, 40);
  display.drawFastHLine(barCenter - (pulseW / 2), 52, pulseW, SSD1306_WHITE);

  display.display();
}

void drawHappyState() {
  display.clearDisplay();

  int rightX = 64 + (EYE_DISTANCE / 2);
  int leftX  = 64 - (EYE_DISTANCE / 2);
  int y = 22;

  display.drawLine(rightX - 9, y + 6, rightX, y - 4, SSD1306_WHITE);
  display.drawLine(rightX - 9, y + 7, rightX, y - 3, SSD1306_WHITE);
  display.drawLine(rightX, y - 4, rightX + 9, y + 6, SSD1306_WHITE);
  display.drawLine(rightX, y - 3, rightX + 9, y + 7, SSD1306_WHITE);

  display.drawLine(leftX - 9, y + 6, leftX, y - 4, SSD1306_WHITE);
  display.drawLine(leftX - 9, y + 7, leftX, y - 3, SSD1306_WHITE);
  display.drawLine(leftX, y - 4, leftX + 9, y + 6, SSD1306_WHITE);
  display.drawLine(leftX, y - 3, leftX + 9, y + 7, SSD1306_WHITE);

  // Ditambahkan parameter tebal (4)
  drawMouth(64, 34, 14, 4, 4);
  display.display();
}

void drawShowingState() {
  display.clearDisplay();

  int miniW = 14 + map(sin(millis() / 150.0) * 100, -100, 100, -2, 2);
  int miniH = 14 + map(cos(millis() / 200.0) * 100, -100, 100, -2, 2);
  
  display.fillRoundRect(64 - 20, 1, miniW, miniH, 6, SSD1306_WHITE);
  display.fillRoundRect(64 + 6,  1, miniW, miniH, 6, SSD1306_WHITE);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  int startLineY = 18;
  int linesToShow = 4;
  for (int i = 0; i < linesToShow; i++) {
    int idx = currentPage * linesToShow + i;
    if (idx < (int)answerLines.size()) {
      display.setCursor(0, startLineY + (i * 9));
      display.print(answerLines[idx]);
    }
  }

  int totalPages = (answerLines.size() + linesToShow - 1) / linesToShow;
  display.setCursor(102, 56);
  display.printf("%d/%d", currentPage + 1, max(1, totalPages));

  display.display();
}

// ============== LOGIC & HELPERS ==============
String htmlEscape(const String& s) {
  String out = s;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  return out;
}

std::vector<String> wrapText(const String& text) {
  std::vector<String> lines;
  String cur;
  int start = 0;
  while (start < (int)text.length()) {
    int sp = text.indexOf(' ', start);
    String word = (sp == -1) ? text.substring(start) : text.substring(start, sp);
    int need = word.length() + (cur.isEmpty() ? 0 : 1);
    if ((int)cur.length() + need > CHARS_PER_LINE) {
      if (!cur.isEmpty()) { lines.push_back(cur); cur = ""; }
      while ((int)word.length() > CHARS_PER_LINE) {
        lines.push_back(word.substring(0, CHARS_PER_LINE));
        word = word.substring(CHARS_PER_LINE);
      }
      cur = word;
    } else {
      if (!cur.isEmpty()) cur += ' ';
      cur += word;
    }
    if (sp == -1) break;
    start = sp + 1;
  }
  if (!cur.isEmpty()) lines.push_back(cur);
  return lines;
}

void idleScreen() {
  oledState = ST_IDLE;
  blinkState = false;
  glanceDirection = 0;
  eyeGlanceOffset = 0;
  blinkTimer = millis();
  glanceTimer = millis();
}

void busyScreen() {
  oledState = ST_BUSY;
}

void startAnswer(const String& text) {
  answerLines = wrapText(text);
  currentPage = 0;
  pageTimer = millis();
  happyTimer = millis();
  oledState = ST_HAPPY;
}

void updateOled() {
  if (otaInProgress) return; 

  unsigned long now = millis();

  switch (oledState) {
    case ST_IDLE:
      drawIdleState();
      break;

    case ST_BUSY:
      drawBusyState();
      break;

    case ST_HAPPY:
      if (now - happyTimer >= HAPPY_DURATION) {
        oledState = ST_SHOWING;
        pageTimer = now;
      } else {
        drawHappyState();
      }
      break;

    case ST_SHOWING: {
      int linesToShow = 4;
      int totalPages = (answerLines.size() + linesToShow - 1) / linesToShow;

      if (now - pageTimer >= PAGE_DELAY_MS) {
        pageTimer = now;
        currentPage++;
        if (currentPage >= totalPages) {
          idleScreen();
          return;
        }
      }
      drawShowingState();
      break;
    }
  }
}

// ============== GEMINI API ==============
const char* GEMINI_URL = "https://generativelanguage.googleapis.com/v1beta/models/gemini-3.6-flash:generateContent?key=";

String askGemini(const String& question) {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(250);
    if (WiFi.status() != WL_CONNECTED) return "WiFi tidak tersambung.";
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient https;
  String url = String(GEMINI_URL) + GEMINI_API_KEY;
  if (!https.begin(client, url)) return "Gagal koneksi HTTPS.";

  https.addHeader("Content-Type", "application/json");
  https.setTimeout(30000);

  JsonDocument req;
  req["contents"][0]["parts"][0]["text"] = persona + " Pertanyaan: " + question;
  String body;
  serializeJson(req, body);

  int code = https.POST(body);
  String answer;

  if (code == 200) {
    JsonDocument filter;
    filter["candidates"][0]["content"]["parts"][0]["text"] = true;
    JsonDocument res;
    String payload = https.getString();
    DeserializationError err = deserializeJson(res, payload, DeserializationOption::Filter(filter));
    if (err) {
      answer = "JSON error: " + String(err.c_str());
    } else {
      answer = res["candidates"][0]["content"]["parts"][0]["text"].as<String>();
      answer.trim();
      if (answer.isEmpty()) answer = "(jawaban kosong)";
    }
  } else {
    answer = "HTTP error: " + String(code);
  }

  https.end();
  return answer;
}

// ============== WEB SERVER ==============
void sendPage(const String& answer, const String& lastQ) {
  String html =
    F("<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>ASTRO</title><style>"
      "body{background:#111;color:#eee;font-family:sans-serif;max-width:480px;margin:auto;padding:16px}"
      "input,textarea{width:100%;box-sizing:border-box;padding:10px;margin:6px 0;background:#222;"
      "color:#eee;border:1px solid #444;border-radius:8px}"
      "button{padding:12px;width:100%;background:#4cf;color:#012;border:0;border-radius:8px;font-weight:bold}"
      ".card{background:#1b1b1b;padding:12px;border-radius:8px;margin:10px 0}"
      ".q{color:#8cf;margin:0 0 6px}.a{margin:0}small{color:#888}"
      "</style></head><body><h2>&#9889; ASTRO</h2>");

  html += F("<form action='/ask' method='get'>"
            "<input name='q' placeholder='Tanya Astro apa saja...' autocomplete='off' required>"
            "<details><summary><small>Kepribadian Astro (opsional)</small></summary>"
            "<textarea name='persona' rows='3'>");
  html += htmlEscape(persona);
  html += F("</textarea></details>"
            "<button type='submit'>TANYA</button></form>");

  html += F("<div class='card'><small><strong>OTA Target:</strong> astro-esp32.local</small></div>");

  if (answer.length()) {
    html += F("<div class='card'><p class='q'>Q: ");
    html += htmlEscape(lastQ);
    html += F("</p><p class='a'>");
    html += htmlEscape(answer);
    html += F("</p></div>");
  }

  if (!historyLog.empty()) {
    html += F("<small>Riwayat:</small>");
    for (int i = (int)historyLog.size() - 1; i >= 0; i--) {
      html += F("<div class='card'><p class='q'>Q: ");
      html += htmlEscape(historyLog[i].q);
      html += F("</p><p class='a'>");
      html += htmlEscape(historyLog[i].a);
      html += F("</p></div>");
    }
  }

  html += F("</body></html>");
  server.send(200, "text/html", html);
}

void handleRoot() { sendPage("", ""); }

void handleAsk() {
  String q = server.arg("q");
  q.trim();
  if (q.isEmpty()) { handleRoot(); return; }

  if (server.hasArg("persona")) {
    String p = server.arg("persona");
    p.trim();
    if (p.length()) persona = p;
  }

  busyScreen();
  updateOled(); 

  String a = askGemini(q);

  historyLog.push_back({q, a});
  if (historyLog.size() > HISTORY_MAX) historyLog.erase(historyLog.begin());

  startAnswer(a);
  sendPage(a, q);
}

// ============== SETUP & LOOP ==============
void setup() {
  Serial.begin(115200);
  pinMode(BTN_PIN, INPUT_PULLUP);
  pinMode(LED_BEACON_PIN, OUTPUT);
  digitalWrite(LED_BEACON_PIN, LOW);

  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    while (true) delay(100);
  }
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.clearDisplay();
  display.println("ASTRO (WEB)");
  display.println("Connecting WiFi...");
  display.display();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(300);

  if (WiFi.status() != WL_CONNECTED) {
    display.clearDisplay();
    display.println("WiFi GAGAL!");
    display.display();
    while (true) delay(100);
  }

  ArduinoOTA.setHostname("astro-esp32");
  if (strlen(OTA_PASSWORD) > 0) ArduinoOTA.setPassword(OTA_PASSWORD);
  
  ArduinoOTA.onStart(onOtaStart);
  ArduinoOTA.onEnd(onOtaEnd);
  ArduinoOTA.onProgress(onOtaProgress);
  ArduinoOTA.onError(onOtaError);
  ArduinoOTA.begin();

  MDNS.begin("astro");

  server.on("/", handleRoot);
  server.on("/ask", handleAsk);
  server.begin();
  
  Serial.println("Web server jalan di http://" + WiFi.localIP().toString());
  
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 20);
  display.println("  ASTRO CONNECTED!");
  display.println();
  display.print("  IP: ");
  display.println(WiFi.localIP().toString());
  display.display();
  delay(5000); 

  idleScreen();
}

void loop() {
  server.handleClient();
  ArduinoOTA.handle();
  updateOled();
  updateBeaconLED();
  
  static unsigned long lastPress = 0;
  if (digitalRead(BTN_PIN) == LOW && millis() - lastPress > 300) {
    lastPress = millis();
    idleScreen();
  }
}