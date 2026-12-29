#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_SHT31.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <algorithm>
#include <time.h>

// ========== hier anpassen ==========
const char* WLAN_NAME     = "Vodafone-D384";
const char* WLAN_PASSWORT = "jAAHQbAuJhFkYcmj";
const char* PI_ADRESSE    = "192.168.0.157";      // IP-Adresse deines Pi
const char* MQTT_NUTZER   = "wegrow";
const char* MQTT_PASSWORT = "WeGrow5002!!";

const unsigned long INTERVALL_S = 5;   // zum Testen 5, im Betrieb 60

// Abstand vom Ultraschallsensor bis zum Tankboden in cm (mit Lineal messen)
const float SENSOR_BIS_BODEN_CM = 30.0;

// Kalibrierung pH: zwei Pufferlösungen und die dabei angezeigten mV
const float PH_A = 7.0, PH_A_MV = 1333;
const float PH_B = 4.0, PH_B_MV = 762;

// Kalibrierung EC: Korrekturfaktor, unkalibriert 1.0
const float EC_K = 1.067;
// ===================================

const int PIN_PH = 1, PIN_EC = 2, PIN_DS18B20 = 4;
const int PIN_SDA = 8, PIN_SCL = 9;
const int PIN_US_RX = 18;   // hier kommt der TX-Draht des Ultraschallsensors an
const int PIN_US_TX = 17;   // hier kommt der RX-Draht des Ultraschallsensors an

WiFiClient netz;
PubSubClient mqtt(netz);
Adafruit_SHT31 sht31;
OneWire oneWire(PIN_DS18B20);
DallasTemperature ds18b20(&oneWire);
String geraeteId;

// 30 Messungen, sortieren, Mittelwert der mittleren 10 (entfernt Ausreißer)
float leseMillivolt(int pin) {
  int w[30];
  for (int i = 0; i < 30; i++) {
    w[i] = analogReadMilliVolts(pin);
    delay(20);
  }
  std::sort(w, w + 30);
  long summe = 0;
  for (int i = 10; i < 20; i++) summe += w[i];
  return summe / 10.0;
}

// Abstand in mm, NAN wenn keine gültige Antwort kommt
float leseAbstandMm() {
  while (Serial1.available()) Serial1.read();
  unsigned long start = millis();
  while (millis() - start < 1000) {
    if (Serial1.available() < 4) { delay(5); continue; }
    if (Serial1.read() != 0xFF) continue;
    int h = Serial1.read(), l = Serial1.read(), pruef = Serial1.read();
    if (((0xFF + h + l) & 0xFF) == pruef) return h * 256 + l;
  }
  return NAN;
}

float berechnePh(float mv) {
  return PH_A + (mv - PH_A_MV) * (PH_B - PH_A) / (PH_B_MV - PH_A_MV);
}

// Formel aus der DFRobot-Bibliothek, Ergebnis in mS/cm bei 25 °C
float berechneEc(float mv, float wasserTemp) {
  float t = isnan(wasserTemp) ? 25.0 : wasserTemp;
  float roh = 1000.0 * mv / 820.0 / 200.0;
  return roh * EC_K / (1.0 + 0.0185 * (t - 25.0));
}

// Zahl als Text für JSON, fehlende Werte werden zu null
String zahl(float wert, int stellen) {
  return isnan(wert) ? String("null") : String(wert, stellen);
}

// Uhrzeit in UTC, z. B. "2026-12-21T20:15:00Z", oder null
String zeitstempel() {
  time_t jetzt = time(nullptr);
  if (jetzt < 1700000000) return "null";
  struct tm t;
  gmtime_r(&jetzt, &t);
  char text[24];
  strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &t);
  return "\"" + String(text) + "\"";
}

void sende(const char* topic, const String& json) {
  bool ok = mqtt.publish(topic, json.c_str());
  Serial.printf("%s %s %s\n", ok ? "gesendet" : "NICHT gesendet", topic, json.c_str());
}

void verbinde() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  static unsigned long letzterVersuch = 0;
  if (letzterVersuch != 0 && millis() - letzterVersuch < 5000) return;
  letzterVersuch = millis();
  Serial.print("Verbinde mit MQTT ... ");
  // Fällt der ESP32 aus, setzt der Server farm/turm1/online selbst auf 0
  if (mqtt.connect(geraeteId.c_str(), MQTT_NUTZER, MQTT_PASSWORT,
                   "farm/turm1/online", 1, true, "0")) {
    mqtt.publish("farm/turm1/online", "1", true);
    Serial.println("verbunden");
  } else {
    Serial.printf("Fehler, Code %d\n", mqtt.state());
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Wire.begin(PIN_SDA, PIN_SCL);
  ds18b20.begin();
  Serial1.begin(9600, SERIAL_8N1, PIN_US_RX, PIN_US_TX);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WLAN_NAME, WLAN_PASSWORT);
  geraeteId = "esp-" + WiFi.macAddress();
  configTime(0, 0, "pool.ntp.org");

  mqtt.setServer(PI_ADRESSE, 1883);
  mqtt.setBufferSize(512);
}

void loop() {
  verbinde();
  mqtt.loop();

  static unsigned long zuletzt = 0;
  if (zuletzt != 0 && millis() - zuletzt < INTERVALL_S * 1000) return;
  zuletzt = millis();

  Serial.printf("\n--- Messung, WLAN %s ---\n",
                WiFi.status() == WL_CONNECTED ? "verbunden" : "NICHT verbunden");

  // Luft
  float luftTemp = NAN, luftFeuchte = NAN;
  if (sht31.begin(0x44)) sht31.readBoth(&luftTemp, &luftFeuchte);
  else Serial.println("SHT31 nicht gefunden");

  // Wassertemperatur
  ds18b20.begin();
  ds18b20.requestTemperatures();
  float wasserTemp = ds18b20.getTempCByIndex(0);
  if (wasserTemp < -50 || wasserTemp > 84) {
    wasserTemp = NAN;
    Serial.println("DS18B20 nicht gefunden");
  }

  // Wasserstand
  float abstand = leseAbstandMm();
  if (isnan(abstand)) Serial.println("Ultraschallsensor antwortet nicht");
  float stand = SENSOR_BIS_BODEN_CM - abstand / 10.0;

  // pH und EC (nicht angeschlossene Eingänge liefern hier Zufallswerte)
  float phMv = leseMillivolt(PIN_PH);
  float ecMv = leseMillivolt(PIN_EC);
  float ph = berechnePh(phMv);
  float ec = berechneEc(ecMv, wasserTemp);

  String ts = "{\"ts\":" + zeitstempel();
  sende("farm/turm1/sensor/klima",
        ts + ",\"temp\":" + zahl(luftTemp, 1) + ",\"rh\":" + zahl(luftFeuchte, 1) + "}");
  sende("farm/turm1/sensor/wasser",
        ts + ",\"wtemp\":" + zahl(wasserTemp, 1) + ",\"level_cm\":" + zahl(stand, 1) +
        ",\"ph\":" + zahl(ph, 2) + ",\"ec\":" + zahl(ec, 2) + "}");
  sende("farm/turm1/sensor/roh",
        ts + ",\"ph_mv\":" + zahl(phMv, 0) + ",\"ec_mv\":" + zahl(ecMv, 0) +
        ",\"abstand_mm\":" + zahl(abstand, 0) + "}");
  sende("farm/turm1/status",
        ts + ",\"rssi\":" + String(WiFi.RSSI()) + ",\"fw\":\"0.5\",\"uptime\":" +
        String(millis() / 1000) + "}");
}
