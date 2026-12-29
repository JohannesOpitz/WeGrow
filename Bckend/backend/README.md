# WeGrow-Backend

Empfängt die Messwerte der ESP32 per MQTT und speichert sie in PostgreSQL.
Es läuft als Dienst auf dem Raspberry Pi und startet nach jedem Neustart von selbst.

## Installieren

```bash
bash installieren.sh
```

Das Skript installiert PostgreSQL und .NET 10 (falls sie fehlen), fragt einmal nach den
Passwörtern, legt die Datenbank an und startet den Dienst. Nach Änderungen am Code
führst du es einfach noch einmal aus.

## Nachsehen

| Was | Befehl |
|---|---|
| Neueste Werte mit Zielbereich | `bash werte.sh` |
| Letzte 20 Messwerte | `bash werte.sh "SELECT * FROM measurement ORDER BY id DESC LIMIT 20"` |
| Läuft der Dienst? | `systemctl status wegrow-backend` (mit `q` beenden) |
| Meldungen live mitlesen | `journalctl -u wegrow-backend -f` (mit Strg+C beenden) |

## Tabellen

| Tabelle | Inhalt |
|---|---|
| `measurement` | Alle Messwerte. `valid = false` heißt: unplausibel, aber gespeichert |
| `sensor` | Sensoren. `calibrated_at` leer heißt: noch nicht kalibriert |
| `threshold` | Zielbereich und Plausibilitätsbereich je Messgröße |
| `tank_calibration` | Abstand bei bekannter Füllmenge |
| `device` | Letzter Zustand jedes ESP32 |
| `current_values` | Ansicht für die Web-App: neueste Werte mit Zielbereich und Status |

Neben pH und EC werden auch die Rohspannungen gespeichert (`ph_raw`, `ec_raw`).
Damit lassen sich alte Werte nach einer Kalibrierung neu berechnen.

## Tank kalibrieren

1. Fülle eine bekannte Menge ein, zum Beispiel 5 Liter.
2. Warte mindestens eine Minute und lies mit `bash werte.sh` den „Abstand zum Wasser“ ab.
3. Trage Liter und Abstand (mm) ein:

```bash
bash werte.sh "INSERT INTO tank_calibration VALUES (5, 250)"
```

Ab zwei Punkten zeigt `werte.sh` den Füllstand in Prozent. 100 % ist die größte
eingetragene Menge. Zwischen zwei Punkten wird linear gerechnet, die Trapezform steckt also
in den Punkten: Je mehr Punkte, desto genauer. Außerhalb der Punkte gibt es keinen Füllstand,
trage deshalb auch den fast leeren und den vollen Tank ein.

Weil der Füllstand immer aus dem gespeicherten Abstand berechnet wird, gilt eine neue
Kalibrierung auch für alte Messwerte. In Litern:

```bash
bash werte.sh "SELECT \"timestamp\", tank_liters(value) FROM measurement WHERE quantity = 'distance' ORDER BY id DESC LIMIT 20"
```

Der Sensor misst erst ab etwa 3 cm. Er muss also auch bei vollem Tank mindestens 3 cm über
dem Wasser hängen. Kleinere Abstände werden als unplausibel markiert.

## Sensor als kalibriert eintragen

```bash
bash werte.sh "UPDATE sensor SET calibrated_at = current_date WHERE name = 'SEN0161'"
```

## Zielbereich ändern

```bash
bash werte.sh "UPDATE threshold SET warn_low = 1.0, warn_high = 1.6 WHERE quantity = 'ec'"
```

## Neu anfangen

Löscht nur die Messwerte, das lässt sich nicht rückgängig machen:

```bash
bash werte.sh "TRUNCATE measurement"
```

Falsches Passwort gespeichert? `sudo rm /etc/wegrow/passwoerter.json` und danach
`installieren.sh` neu starten.
