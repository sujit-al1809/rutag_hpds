#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <HX711.h>
#include <Preferences.h>

// -------------------------------------------------------------
// Wi-Fi + Flask backend
// -------------------------------------------------------------
// Fill these in for your own network before flashing.
const char* wifi_ssid = "YOUR_WIFI_SSID";
const char* wifi_pass = "YOUR_WIFI_PASSWORD";

// IP of the machine running the Flask server (app.py), on the same network
// as this device. Find it with `ipconfig` (Windows) or `ip addr` (Linux).
const char* flask_host = "192.168.1.100";
const uint16_t flask_port = 5000;

// -------------------------------------------------------------
// ESP32 Pin Assignment Matrix
// -------------------------------------------------------------
#define THERMISTOR_PIN  34
#define RH_PIN          35

#define DOUT_PIN        32
#define CLK_PIN         33

#define HEATER_RELAY    25
#define DEHUMID_RELAY   26

#define BUTTON_MODE     13
#define BUTTON_UP       12
#define BUTTON_DOWN     14
#define BUTTON_START    27
#define BUTTON_ZERO     15

// -------------------------------------------------------------
// Sensor Calibration Offsets
// -------------------------------------------------------------
const float TEMP_OFFSET = 0.0;
const float RH_OFFSET   = 0.0;

// -------------------------------------------------------------
// System Configuration Parameters
// -------------------------------------------------------------
bool isManualMode = false;

float initialTemp    = 36.0;
float tempStep       = 2.0;
float maxTempLimit   = 65.0;
float initialRH      = 40.0;
float rhStep         = 2.0;
float weightStepPct  = 5.0;
float stopWeight     = 470.0;

float manualTargetTemp = 36.0;
float manualTargetRH   = 40.0;

float targetTemp = 36.0;
float targetRH   = 40.0;
float currentWeight = 0.0;
float initialWeight = 0.0;
bool isChamberActive = false;

const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

bool heaterStatus = false;
bool dehumidStatus = false;

unsigned long heaterOffTimestamp = 0;
const unsigned long HEATER_LOCKOUT_TIME = 60000;
const float TEMP_DROP_THRESHOLD = 2.0;
const float RH_HYSTERESIS = 3.0;

float calibration_factor = 430.7;
const float SERIES_RESISTOR     = 10000.0;
const float THERMISTOR_NOMINAL  = 10000.0;
const float TEMPERATURE_NOMINAL = 25.0;
const float B_COEFFICIENT       = 3950.0;

HX711 scale;
LiquidCrystal_I2C lcd(0x27, 16, 2);
Preferences preferences;
WiFiClient flaskClient;

unsigned long lastDisplayUpdate = 0;
unsigned long lastScaleRead = 0;
unsigned long lastConfigFetch = 0;
unsigned long lastTelemetryPost = 0;

// -------------------------------------------------------------
// Helpers
// -------------------------------------------------------------
float readTemperatureESP32();
float readHumidityESP32();
void updateDisplay(float t, float rh, float w);
void startChamberCycle();
void checkPhysicalButtons();
bool connectWiFi();
bool fetchDeviceConfigFromFlask();
bool pushTelemetryToFlask(float w, float t, float rh, bool heater, bool dehumid, bool chamberActive);
String httpGetBody(const String& url);
String httpGetPath(const String& path);
String jsonExtractString(const String& json, const String& key);
float jsonExtractFloat(const String& json, const String& key, float fallback);
bool jsonExtractBool(const String& json, const String& key, bool fallback);

// -------------------------------------------------------------
// JSON helpers for a flat object
// -------------------------------------------------------------
String jsonExtractString(const String& json, const String& key) {
  String needle = "\"" + key + "\":";
  int pos = json.indexOf(needle);
  if (pos < 0) return "";
  pos += needle.length();
  while (pos < (int)json.length() && json[pos] == ' ') pos++;
  if (pos >= (int)json.length() || json[pos] != '"') return "";
  pos++;
  int end = json.indexOf('"', pos);
  if (end < 0) return "";
  return json.substring(pos, end);
}

float jsonExtractFloat(const String& json, const String& key, float fallback) {
  String needle = "\"" + key + "\":";
  int pos = json.indexOf(needle);
  if (pos < 0) return fallback;
  pos += needle.length();
  while (pos < (int)json.length() && json[pos] == ' ') pos++;
  int end = pos;
  while (end < (int)json.length()) {
    char c = json[end];
    if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') {
      end++;
      continue;
    }
    break;
  }
  return json.substring(pos, end).toFloat();
}

bool jsonExtractBool(const String& json, const String& key, bool fallback) {
  String needle = "\"" + key + "\":";
  int pos = json.indexOf(needle);
  if (pos < 0) return fallback;
  pos += needle.length();
  while (pos < (int)json.length() && json[pos] == ' ') pos++;
  if (json.startsWith("true", pos)) return true;
  if (json.startsWith("false", pos)) return false;
  if (json.startsWith("1", pos)) return true;
  if (json.startsWith("0", pos)) return false;
  return fallback;
}

String httpGetBody(const String& url) {
  HTTPClient http;
  http.setTimeout(3000);
  http.begin(flaskClient, url);
  int code = http.GET();
  String body = (code > 0) ? http.getString() : "";
  if (code <= 0) {
    Serial.print("HTTP GET failed for ");
    Serial.print(url);
    Serial.print(" code=");
    Serial.println(code);
  }
  http.end();
  return body;
}

String httpGetPath(const String& path) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(5000);
  http.useHTTP10(false);
  http.setReuse(false);

  Serial.print("Attempting GET https://");
  Serial.print(flask_host);
  Serial.print(":");
  Serial.print(flask_port);
  Serial.println(path);

  bool started = http.begin(client, flask_host, flask_port, path);
  if (!started) {
    Serial.print("ERROR: HTTP begin failed for path ");
    Serial.println(path);
    return "";
  }

  Serial.println("HTTP begin succeeded, attempting GET...");
  int code = http.GET();

  Serial.print("HTTP GET response code: ");
  Serial.println(code);

  if (code == -1) {
    Serial.println("ERROR: Connection timeout or refused");
  }

  String body = (code > 0) ? http.getString() : "";

  if (code <= 0) {
    Serial.print("HTTP GET failed for ");
    Serial.print(path);
    Serial.print(" code=");
    Serial.println(code);
  } else {
    Serial.print("HTTP GET success, body length: ");
    Serial.println(body.length());
  }
  http.end();
  return body;
}

// -------------------------------------------------------------
// Wi-Fi
// -------------------------------------------------------------
// Raw TCP probe: separates "network path blocked" from "HTTP layer problem".
void probeFlaskSocket() {
  WiFiClient probe;
  Serial.print("TCP probe ");
  Serial.print(flask_host);
  Serial.print(":");
  Serial.print(flask_port);
  Serial.print(" ... ");

  if (probe.connect(flask_host, flask_port, 5000)) {
    Serial.println("CONNECTED (network path is fine)");
    probe.stop();
  } else {
    Serial.println("FAILED (nothing is reachable at that address)");
  }

  Serial.print("Free heap: ");
  Serial.println(ESP.getFreeHeap());
}

bool connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifi_ssid, wifi_pass);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
  }

  if (WiFi.status() == WL_CONNECTED) {
    // Power save causes multi-hundred-ms latency and packet loss, which makes
    // short-lived TCP connections fail. Must be off for reliable HTTP.
    WiFi.setSleep(false);

    Serial.print("Gateway IP: ");
    Serial.println(WiFi.gatewayIP());
    Serial.print("Signal (RSSI): ");
    Serial.println(WiFi.RSSI());

    probeFlaskSocket();
  }

  return WiFi.status() == WL_CONNECTED;
}

// -------------------------------------------------------------
// Flask sync
// -------------------------------------------------------------
bool fetchDeviceConfigFromFlask() {
  if (WiFi.status() != WL_CONNECTED) return false;

  String body = httpGetPath("/api/device/config");
  if (body.length() == 0) {
    Serial.println("Config fetch failed: empty body");
    return false;
  }

  isManualMode     = jsonExtractBool(body, "op_mode", isManualMode) == 1;
  maxTempLimit     = jsonExtractFloat(body, "max_t", maxTempLimit);
  stopWeight       = jsonExtractFloat(body, "stop_w", stopWeight);
  initialTemp      = jsonExtractFloat(body, "init_t", initialTemp);
  weightStepPct    = jsonExtractFloat(body, "w_step_pct", weightStepPct);
  tempStep         = jsonExtractFloat(body, "t_step", tempStep);
  initialRH        = jsonExtractFloat(body, "init_rh", initialRH);
  rhStep           = jsonExtractFloat(body, "rh_step", rhStep);
  manualTargetTemp = jsonExtractFloat(body, "man_t", manualTargetTemp);
  manualTargetRH   = jsonExtractFloat(body, "man_rh", manualTargetRH);
  bool active      = jsonExtractBool(body, "is_active", isChamberActive);

  if (active != isChamberActive) {
    isChamberActive = active;
    if (isChamberActive) {
      initialWeight = currentWeight > 10.0 ? currentWeight : initialWeight;
      heaterOffTimestamp = 0;
    }
  }

  Serial.print("Config fetched, manual mode: ");
  Serial.println(isManualMode ? "true" : "false");

  return true;
}

bool pushTelemetryToFlask(float w, float t, float rh, bool heater, bool dehumid, bool chamberActive) {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(5000);
  http.useHTTP10(false);
  http.setReuse(false);

  bool started = http.begin(client, flask_host, flask_port, "/api/device/telemetry");
  if (!started) {
    Serial.println("HTTP begin failed for /api/device/telemetry");
    return false;
  }

  http.addHeader("Content-Type", "application/json");

  String body = "{";
  body += "\"current_weight\":" + String(w, 1) + ",";
  body += "\"current_temp\":" + String(t, 1) + ",";
  body += "\"current_rh\":" + String(rh, 1) + ",";
  body += "\"heater_status\":" + String(heater ? "true" : "false") + ",";
  body += "\"dehumid_status\":" + String(dehumid ? "true" : "false") + ",";
  body += "\"is_chamber_active\":" + String(chamberActive ? "true" : "false");
  body += "}";

  int code = http.POST(body);
  String response = http.getString();

  if (code <= 0) {
    Serial.print("HTTP POST failed for /api/device/telemetry");
    Serial.print(" code=");
    Serial.println(code);
  }

  http.end();

  Serial.print("Telemetry POST code: ");
  Serial.println(code);
  if (response.length() > 0) {
    Serial.println(response);
  }

  return code >= 200 && code < 300;
}

// -------------------------------------------------------------
// Setup
// -------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  pinMode(HEATER_RELAY, OUTPUT);
  pinMode(DEHUMID_RELAY, OUTPUT);
  digitalWrite(HEATER_RELAY, RELAY_OFF);
  digitalWrite(DEHUMID_RELAY, RELAY_OFF);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  analogSetPinAttenuation(THERMISTOR_PIN, ADC_11db);
  analogSetPinAttenuation(RH_PIN, ADC_11db);

  pinMode(BUTTON_MODE, INPUT_PULLUP);
  pinMode(BUTTON_UP, INPUT_PULLUP);
  pinMode(BUTTON_DOWN, INPUT_PULLUP);
  pinMode(BUTTON_START, INPUT_PULLUP);
  pinMode(BUTTON_ZERO, INPUT_PULLUP);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("  DRYER SYSTEM  ");
  lcd.setCursor(0, 1);
  lcd.print("Connecting WiFi");

  preferences.begin("dryer_cfg", false);
  isManualMode     = preferences.getBool("man_mode", false);
  initialTemp      = preferences.getFloat("init_t", 36.0);
  tempStep         = preferences.getFloat("t_step", 2.0);
  maxTempLimit     = preferences.getFloat("max_t", 65.0);
  initialRH        = preferences.getFloat("init_rh", 40.0);
  rhStep           = preferences.getFloat("rh_step", 2.0);
  weightStepPct    = preferences.getFloat("w_step_pct", 5.0);
  stopWeight       = preferences.getFloat("stop_w", 470.0);
  manualTargetTemp = preferences.getFloat("man_t", 36.0);
  manualTargetRH   = preferences.getFloat("man_rh", 40.0);

  if (connectWiFi()) {
    Serial.print("WiFi connected, IP: ");
    Serial.println(WiFi.localIP());
    fetchDeviceConfigFromFlask();
  } else {
    Serial.println("WiFi connection failed");
  }

  scale.begin(DOUT_PIN, CLK_PIN);
  delay(200);
  if (scale.wait_ready_timeout(1000)) {
    scale.set_scale(calibration_factor);
    scale.tare();
  }

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi Ready      ");
  lcd.setCursor(0, 1);
  lcd.print(WiFi.status() == WL_CONNECTED ? "Flask Connected" : "Offline Mode    ");
  delay(1500);
  lcd.clear();
}

// -------------------------------------------------------------
// Main loop
// -------------------------------------------------------------
void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }

  checkPhysicalButtons();

  if (millis() - lastScaleRead >= 250) {
    if (scale.is_ready()) {
      float val = scale.get_units(1);
      if (!isnan(val)) currentWeight = val;
    }
    if (currentWeight < 0) currentWeight = 0;
    if (abs(currentWeight) < 0.5) currentWeight = 0;

    if (initialWeight <= 0.0 && currentWeight > 10.0) {
      initialWeight = currentWeight;
    }

    lastScaleRead = millis();
  }

  float currentTemp = readTemperatureESP32();
  float currentRH   = readHumidityESP32();

  if (!isManualMode) {
    if (initialWeight > 0.0 && currentWeight <= initialWeight) {
      float weightStepGrams = initialWeight * (weightStepPct / 100.0f);
      if (weightStepGrams > 0.0) {
        float totalWeightLoss = initialWeight - currentWeight;
        int completedSteps = (int)(totalWeightLoss / weightStepGrams);
        float calculatedTemp = initialTemp + (completedSteps * tempStep);
        targetTemp = min(calculatedTemp, maxTempLimit);
        targetRH = max(5.0f, initialRH - (completedSteps * rhStep));
      }
    } else {
      targetTemp = min(initialTemp, maxTempLimit);
      targetRH   = initialRH;
    }
  } else {
    targetTemp = min(manualTargetTemp, maxTempLimit);
    targetRH   = manualTargetRH;
  }

  if (isChamberActive && !isManualMode && currentWeight <= stopWeight && currentWeight > 0.0) {
    isChamberActive = false;
  }

  if (isChamberActive) {
    if (currentTemp >= maxTempLimit) {
      digitalWrite(HEATER_RELAY, RELAY_OFF);
      if (heaterStatus) {
        heaterStatus = false;
        heaterOffTimestamp = millis();
      }
    }
    else if (currentTemp >= targetTemp) {
      if (heaterStatus) {
        digitalWrite(HEATER_RELAY, RELAY_OFF);
        heaterStatus = false;
        heaterOffTimestamp = millis();
      }
    }
    else if (!heaterStatus) {
      bool timeElapsed = (heaterOffTimestamp == 0) || (millis() - heaterOffTimestamp >= HEATER_LOCKOUT_TIME);
      bool tempDropped = (heaterOffTimestamp == 0) || (currentTemp <= (targetTemp - TEMP_DROP_THRESHOLD));
      if (timeElapsed && tempDropped) {
        digitalWrite(HEATER_RELAY, RELAY_ON);
        heaterStatus = true;
      }
    }

    if (currentRH > (targetRH + RH_HYSTERESIS)) {
      digitalWrite(DEHUMID_RELAY, RELAY_ON);
      dehumidStatus = true;
    } else if (currentRH <= targetRH) {
      digitalWrite(DEHUMID_RELAY, RELAY_OFF);
      dehumidStatus = false;
    }
  } else {
    digitalWrite(HEATER_RELAY, RELAY_OFF);
    digitalWrite(DEHUMID_RELAY, RELAY_OFF);
    heaterStatus = false;
    dehumidStatus = false;
  }

  if (millis() - lastDisplayUpdate >= 300) {
    updateDisplay(currentTemp, currentRH, currentWeight);
    lastDisplayUpdate = millis();
  }

  if (WiFi.status() == WL_CONNECTED && millis() - lastConfigFetch >= 5000) {
    fetchDeviceConfigFromFlask();
    lastConfigFetch = millis();
  }

  if (WiFi.status() == WL_CONNECTED && millis() - lastTelemetryPost >= 2000) {
    bool ok = pushTelemetryToFlask(currentWeight, currentTemp, currentRH, heaterStatus, dehumidStatus, isChamberActive);
    if (!ok) {
      Serial.println("Telemetry upload failed");
    }
    lastTelemetryPost = millis();
  }
}

// -------------------------------------------------------------
// Button handler
// -------------------------------------------------------------
void startChamberCycle() {
  isChamberActive = !isChamberActive;
  if (isChamberActive) {
    initialWeight = currentWeight;
    heaterOffTimestamp = 0;
  }
}

void checkPhysicalButtons() {
  static unsigned long lastStartBtnTime = 0;
  static unsigned long lastZeroBtnTime  = 0;

  if (digitalRead(BUTTON_START) == LOW && (millis() - lastStartBtnTime > 300)) {
    lastStartBtnTime = millis();
    startChamberCycle();
  }

  if (digitalRead(BUTTON_ZERO) == LOW && (millis() - lastZeroBtnTime > 300)) {
    lastZeroBtnTime = millis();
    if (scale.is_ready()) {
      scale.tare();
      initialWeight = 0.0;
      lcd.setCursor(10, 0);
      lcd.print("ZEROED");
      delay(300);
    }
  }
}

// -------------------------------------------------------------
// Sensors
// -------------------------------------------------------------
float readTemperatureESP32() {
  static float lastGoodTemp = 25.0;
  static float smoothedTemp = -1.0;
  float mVsum = 0.0;
  int validSamples = 0;

  for (int i = 0; i < 40; i++) {
    float mv = (float)analogReadMilliVolts(THERMISTOR_PIN);
    if (mv > 100.0 && mv < 3100.0) {
      mVsum += mv;
      validSamples++;
    }
    delayMicroseconds(100);
  }

  if (validSamples == 0) return lastGoodTemp;

  float avgMv = mVsum / (float)validSamples;
  float rawRatio = avgMv / 3300.0f;

  if (rawRatio >= 0.99f || rawRatio <= 0.01f) return lastGoodTemp;

  float resistance = SERIES_RESISTOR * (rawRatio / (1.0f - rawRatio));
  float steinhart = log(resistance / THERMISTOR_NOMINAL) / B_COEFFICIENT + 1.0 / (TEMPERATURE_NOMINAL + 273.15);
  float rawTemp = (1.0 / steinhart - 273.15) + TEMP_OFFSET;

  if (smoothedTemp < 0) {
    smoothedTemp = rawTemp;
  } else {
    const float ALPHA = 0.05f;
    smoothedTemp = (rawTemp * ALPHA) + (smoothedTemp * (1.0f - ALPHA));
  }

  lastGoodTemp = smoothedTemp;
  return smoothedTemp;
}

float readHumidityESP32() {
  float voltageSum = 0.0;
  for (int i = 0; i < 20; i++) {
    voltageSum += (float)analogReadMilliVolts(RH_PIN);
    delayMicroseconds(100);
  }

  float voltage = (voltageSum / 20.0) / 1000.0;
  float rawRh = (voltage - 0.484) * (100.0 / (2.420 - 0.484));
  rawRh = rawRh + RH_OFFSET;
  rawRh = constrain(rawRh, 0.0, 100.0);

  static float smoothedRh = -1.0;
  if (smoothedRh < 0) {
    smoothedRh = rawRh;
  }

  const float ALPHA = 0.02;
  smoothedRh = (rawRh * ALPHA) + (smoothedRh * (1.0 - ALPHA));
  return smoothedRh;
}

// -------------------------------------------------------------
// LCD
// -------------------------------------------------------------
void updateDisplay(float t, float rh, float w) {
  lcd.setCursor(0, 0);
  lcd.print("T:");
  lcd.print(t, 1);
  lcd.print("/");
  lcd.print((int)round(targetTemp));
  lcd.print("C");
  lcd.print(heaterStatus ? "*" : " ");

  lcd.setCursor(0, 1);
  lcd.print("H:");
  lcd.print((int)round(rh));
  lcd.print("/");
  lcd.print((int)round(targetRH));
  lcd.print("%");
  lcd.print(dehumidStatus ? "*" : " ");

  lcd.setCursor(11, 1);
  if (isManualMode) {
    lcd.print(" [MAN]");
  } else {
    float weightKg = w / 1000.0;
    lcd.print(weightKg, 2);
    lcd.print("kg");
  }

  lcd.setCursor(12, 0);
  lcd.print(isChamberActive ? " RUN" : "STOP");
}
