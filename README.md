# WeGrow

Kurzanleitung: Mit dem Pi verbinden und MQTT mitlesen

Pi einschalten, etwa 1 Minute warten.
In VS Code unten links auf das blaue ><-Symbol klicken, dann Connect to Host… und wegrow wählen.
Unten links steht dann „SSH: wegrow“. Über Terminal → New Terminal öffnest du ein Terminal. Vorne muss johannes@wegrow:~ $ stehen.
Ohne VS Code geht es auch in der PowerShell: ssh johannes@192.168.0.157

MQTT-Nachrichten ansehen
Im Terminal auf dem Pi eingeben (dein MQTT-Passwort einsetzen, die Anführungszeichen bleiben):

mosquitto_sub -h localhost -u wegrow -P 'DEIN_PASSWORT' -t 'farm/#' -v
Jetzt erscheinen alle 10 Sekunden die Werte des ESP32. Beenden mit Strg+C.

Selbst eine Testnachricht schicken (in einem zweiten Terminal über das +):

mosquitto_pub -h localhost -u wegrow -P 'DEIN_PASSWORT' -t farm/turm1/test -m 'Hallo'