#include <WiFi.h>
#include <PubSubClient.h>

// ---------- hier anpassen ----------
const char* WLAN_NAME     = "Vodafone-D384";
const char* WLAN_PASSWORT = "jAAHQbAuJhFkYcmj";
const char* PI_ADRESSE    = "192.168.0.157";      // IP-Adresse deines Pi
const char* MQTT_NUTZER   = "wegrow";
const char* MQTT_PASSWORT = "WeGrow5002!!";
// -----------------------------------

WiFiClient netz;
PubSubClient mqtt(netz);

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("Verbinde mit WLAN ...");
  WiFi.begin(WLAN_NAME, WLAN_PASSWORT);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("WLAN verbunden, meine Adresse: ");
  Serial.println(WiFi.localIP());
  mqtt.setServer(PI_ADRESSE, 1883);
}

void loop() {
  if (!mqtt.connected()) {
    Serial.print("Verbinde mit MQTT ... ");
    if (mqtt.connect("esp-test", MQTT_NUTZER, MQTT_PASSWORT)) {
      Serial.println("verbunden");
    } else {
      Serial.print("Fehler, Code ");
      Serial.println(mqtt.state());
      delay(3000);
      return;
    }
  }
  mqtt.loop();

  static unsigned long zuletzt = 0;
  if (millis() - zuletzt >= 5000) {
    zuletzt = millis();
    bool ok = mqtt.publish("farm/turm1/test", "Hallo vom ESP32");
    Serial.println(ok ? "Nachricht gesendet" : "Senden fehlgeschlagen");
  }
}