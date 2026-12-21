#include <WiFi.h>
#include <PubSubClient.h>
#include <algorithm>

// ---------- hier anpassen ----------
const char* WLAN_NAME     = "Vodafone-D384"; 
const char* WLAN_PASSWORT = "jAAHQbAuJhFkYcmj"; 
const char* PI_ADRESSE    = "192.168.0.157";     
 // IP-Adresse deines Pi 
const char* MQTT_NUTZER   = "wegrow"; 
const char* MQTT_PASSWORT = "WeGrow5002!!";
// -----------------------------------

const char* TOPIC = "farm/turm1/test";
const unsigned long INTERVALL_MS = 10000;   // alle 10 Sekunden

const int PIN_EC    = 2;    // A der EC-Platine
const int PIN_US_RX = 18;   // TX-Draht (weiß) des Ultraschallsensors
const int PIN_US_TX = 17;   // RX-Draht (gelb) des Ultraschallsensors

WiFiClient netz;
PubSubClient mqtt(netz);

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

// Abstand in mm, -1 wenn keine gültige Antwort kommt
int leseAbstandMm() {
  while (Serial1.available()) Serial1.read();
  unsigned long start = millis();
  while (millis() - start < 1000) {
    if (Serial1.available() < 4) { delay(5); continue; }
    if (Serial1.read() != 0xFF) continue;
    int h = Serial1.read(), l = Serial1.read(), pruef = Serial1.read();
    if (((0xFF + h + l) & 0xFF) == pruef) return h * 256 + l;
  }
  return -1;
}

void verbinde() {
  while (!mqtt.connected()) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("Warte auf WLAN ...");
      delay(1000);
      continue;
    }
    Serial.print("Verbinde mit MQTT ... ");
    if (mqtt.connect("esp-test", MQTT_NUTZER, MQTT_PASSWORT)) {
      Serial.println("verbunden");
    } else {
      Serial.printf("Fehler, Code %d\n", mqtt.state());
      delay(3000);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial1.begin(9600, SERIAL_8N1, PIN_US_RX, PIN_US_TX);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WLAN_NAME, WLAN_PASSWORT);
  mqtt.setServer(PI_ADRESSE, 1883);
}

void loop() {
  verbinde();
  mqtt.loop();

  static unsigned long zuletzt = 0;
  if (zuletzt != 0 && millis() - zuletzt < INTERVALL_MS) return;
  zuletzt = millis();

  // EC in mS/cm, noch unkalibriert und für 25 °C gerechnet
  float ecMv = leseMillivolt(PIN_EC);
  float ec = 1000.0 * ecMv / 820.0 / 200.0;

  int abstand = leseAbstandMm();
  String abstandText = abstand < 0 ? String("null") : String(abstand / 10.0, 1);

  String json = "{\"ec\":" + String(ec, 2) + ",\"ec_mv\":" + String(ecMv, 0) +
                ",\"abstand_cm\":" + abstandText + "}";
  bool ok = mqtt.publish(TOPIC, json.c_str());
  Serial.printf("%s %s\n", ok ? "gesendet" : "NICHT gesendet", json.c_str());
}
