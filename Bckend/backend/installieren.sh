#!/usr/bin/env bash
# Richtet das WeGrow-Backend auf dem Raspberry Pi ein.
# Nach Code-Änderungen einfach noch einmal ausführen, Daten bleiben erhalten.
set -euo pipefail
cd "$(dirname "$0")"

PASSWOERTER=/etc/wegrow/passwoerter.json
PROGRAMM=/opt/wegrow/backend

if [ "$(id -u)" -eq 0 ]; then
    echo "Bitte ohne sudo starten: bash installieren.sh"
    exit 1
fi

als_postgres() { (cd / && sudo -u postgres psql -qtA -v ON_ERROR_STOP=1 "$@"); }

echo "== 1/5 PostgreSQL =="
if ! command -v psql >/dev/null || ! id postgres >/dev/null 2>&1; then
    sudo apt-get update
    sudo apt-get install -y postgresql
fi

echo "== 2/5 .NET 10 =="
export PATH="$HOME/.dotnet:$PATH"
if ! command -v dotnet >/dev/null || ! dotnet --list-sdks | grep -q '^10\.'; then
    curl -fsSL https://dot.net/v1/dotnet-install.sh -o /tmp/dotnet-install.sh
    bash /tmp/dotnet-install.sh --channel 10.0
fi

echo "== 3/5 Datenbank und Passwörter =="
if sudo test -f "$PASSWOERTER"; then
    echo "Passwörter sind schon gespeichert."
else
    echo "Beim Tippen siehst du nichts, das ist normal."
    read -rsp "MQTT-Passwort (dasselbe wie im ESP32-Programm): " MQTT_PW; echo
    if command -v mosquitto_sub >/dev/null &&
       ! mosquitto_sub -h localhost -u wegrow -P "$MQTT_PW" -t 'farm/#' -E; then
        echo "Mosquitto lehnt die Anmeldung ab. Bitte das Skript neu starten und das Passwort prüfen."
        exit 1
    fi

    if [ "$(als_postgres -c "SELECT 1 FROM pg_roles WHERE rolname = 'wegrow'")" = 1 ]; then
        read -rsp "Datenbank-Passwort (hast du schon vergeben): " DB_PW; echo
    else
        read -rsp "Neues Datenbank-Passwort (denk dir eins aus): " DB_PW; echo
        read -rsp "Datenbank-Passwort wiederholen: " DB_PW2; echo
        if [ -z "$DB_PW" ] || [ "$DB_PW" != "$DB_PW2" ]; then
            echo "Das Passwort ist leer oder die Eingaben sind verschieden. Bitte das Skript neu starten."
            exit 1
        fi
        als_postgres <<< "CREATE ROLE wegrow LOGIN PASSWORD '${DB_PW//\'/\'\'}'"
    fi
    if [ "$(als_postgres -c "SELECT 1 FROM pg_database WHERE datname = 'wegrow'")" != 1 ]; then
        als_postgres -c "CREATE DATABASE wegrow OWNER wegrow"
    fi
    if ! PGPASSWORD="$DB_PW" psql -h localhost -U wegrow -d wegrow -qtAc "SELECT 1" >/dev/null; then
        echo "Das Datenbank-Passwort stimmt nicht. Bitte das Skript neu starten."
        exit 1
    fi

    sudo install -d -m 755 /etc/wegrow
    sudo install -m 600 -o "$USER" /dev/null "$PASSWOERTER"
    MQTT_PW="$MQTT_PW" DB_PW="$DB_PW" python3 -c '
import json, os
print(json.dumps({"Mqtt": {"Passwort": os.environ["MQTT_PW"]},
                  "Datenbank": {"Passwort": os.environ["DB_PW"]}}, indent=2))' > "$PASSWOERTER"
fi

echo "== 4/5 Programm bauen =="
sudo install -d -o "$USER" "$PROGRAMM"
dotnet publish WeGrow.Backend.csproj -c Release -o "$PROGRAMM"

echo "== 5/5 Als Dienst starten =="
sudo tee /etc/systemd/system/wegrow-backend.service >/dev/null <<EOF
[Unit]
Description=WeGrow Backend (MQTT nach PostgreSQL)
After=network-online.target mosquitto.service postgresql.service
Wants=network-online.target

[Service]
Type=notify
User=$USER
ExecStart=$(command -v dotnet) $PROGRAMM/WeGrow.Backend.dll
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable wegrow-backend
sudo systemctl restart wegrow-backend

sleep 8
echo
journalctl -u wegrow-backend -n 5 --no-pager -o cat
echo
echo "Fertig. Aktuelle Werte ansehen: bash werte.sh"
