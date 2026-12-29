#!/usr/bin/env bash
# Zeigt die neuesten Messwerte. Mit eigenem SQL: bash werte.sh "SELECT ..."
PGPASSWORD=$(python3 -c 'import json; print(json.load(open("/etc/wegrow/passwoerter.json"))["Datenbank"]["Passwort"])') \
    psql -h localhost -U wegrow -d wegrow -P pager=off -c "${1:-SELECT label, value, unit, warn_low AS von, warn_high AS bis, status, calibrated AS kalibriert, to_char(\"timestamp\", 'DD.MM. HH24:MI:SS') AS zeit FROM current_values ORDER BY label}"
