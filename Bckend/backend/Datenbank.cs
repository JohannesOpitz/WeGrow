using System.Globalization;
using System.Text.Json;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.Logging;
using Npgsql;

namespace WeGrow.Backend;

/// <summary>Legt das Schema an und schreibt Messwerte und Gerätezustand in PostgreSQL.</summary>
public class Datenbank(IConfiguration config, ILogger<Datenbank> log)
{
    // JSON-Feld im jeweiligen Topic -> Messgröße in der Datenbank und Sensor
    private static readonly Dictionary<string, (string Feld, string Groesse, string Sensor)[]> Zuordnung = new()
    {
        ["sensor/klima"] =
        [
            ("temp", "air_temp", "SHT31-D"),
            ("rh", "air_humidity", "SHT31-D")
        ],
        ["sensor/wasser"] =
        [
            ("wtemp", "water_temp", "DS18B20"),
            ("level_cm", "water_level", "A0221AU"),
            ("ph", "ph", "SEN0161"),
            ("ec", "ec", "DFR0300")
        ],
        ["sensor/roh"] =
        [
            ("ph_mv", "ph_raw", "SEN0161"),
            ("ec_mv", "ec_raw", "DFR0300"),
            ("abstand_mm", "distance", "A0221AU")
        ]
    };

    private readonly NpgsqlDataSource _db = NpgsqlDataSource.Create(new NpgsqlConnectionStringBuilder
    {
        Host = config["Datenbank:Server"],
        Port = config.GetValue<int>("Datenbank:Port"),
        Database = config["Datenbank:Name"],
        Username = config["Datenbank:Benutzer"],
        Password = config["Datenbank:Passwort"]
    });

    // Zuletzt gespeicherte Wasserhöhe je Gerät, siehe SpeichereMesswerte
    private readonly Dictionary<string, (long Id, DateTime Empfangen)> _letzteHoehe = [];

    public async Task RichteEin(CancellationToken stop)
    {
        using var datei = new StreamReader(typeof(Datenbank).Assembly.GetManifestResourceStream("schema.sql")!);
        await using var befehl = _db.CreateCommand(await datei.ReadToEndAsync(stop));
        await befehl.ExecuteNonQueryAsync(stop);
    }

    public async Task Speichere(Nachricht n, CancellationToken stop)
    {
        // Aufbau: farm/<Gerät>/<Art>, z. B. farm/turm1/sensor/wasser
        var teile = n.Topic.Split('/', 3);
        if (teile.Length < 3) return;
        var (geraet, art) = (teile[1], teile[2]);

        if (art == "online")
        {
            await SpeichereOnline(geraet, n.Inhalt == "1", stop);
            return;
        }
        if (art != "status" && !Zuordnung.ContainsKey(art)) return;

        using var json = JsonDocument.Parse(n.Inhalt);
        if (json.RootElement.ValueKind != JsonValueKind.Object) throw new JsonException("kein JSON-Objekt");

        if (art == "status") await SpeichereStatus(geraet, json.RootElement, n.Empfangen, stop);
        else await SpeichereMesswerte(geraet, art, json.RootElement, n.Empfangen, stop);
    }

    private async Task SpeichereMesswerte(
        string geraet, string art, JsonElement json, DateTime empfangen, CancellationToken stop)
    {
        var zeit = Messzeit(json, empfangen);
        await using var verbindung = await _db.OpenConnectionAsync(stop);
        await using var transaktion = await verbindung.BeginTransactionAsync(stop);
        long? hoeheId = null;

        foreach (var (feld, groesse, sensor) in Zuordnung[art])
        {
            // Fehlt der Sensor, schickt der ESP32 null. Dann wird nichts gespeichert.
            if (Zahl(json, feld) is not { } wert) continue;

            await using var befehl = new NpgsqlCommand("""
                INSERT INTO measurement ("timestamp", sensor_id, quantity, value, unit, valid)
                SELECT @zeit, s.id, t.quantity, @wert, t.unit,
                       @wert >= coalesce(t.plaus_low, '-Infinity') AND @wert <= coalesce(t.plaus_high, 'Infinity')
                FROM threshold t, sensor s
                WHERE t.quantity = @groesse AND s.name = @sensor
                RETURNING id, valid
                """, verbindung, transaktion);
            befehl.Parameters.AddWithValue("zeit", zeit);
            befehl.Parameters.AddWithValue("wert", wert);
            befehl.Parameters.AddWithValue("groesse", groesse);
            befehl.Parameters.AddWithValue("sensor", sensor);

            long id;
            bool gueltig;
            await using (var zeile = await befehl.ExecuteReaderAsync(stop))
            {
                if (!await zeile.ReadAsync(stop))
                {
                    log.LogWarning("{Groesse} oder {Sensor} fehlt in der Datenbank", groesse, sensor);
                    continue;
                }
                (id, gueltig) = (zeile.GetInt64(0), zeile.GetBoolean(1));
            }

            if (groesse == "water_level") hoeheId = id;
            if (!gueltig) log.LogInformation("{Groesse} = {Wert} ist unplausibel", groesse, wert);

            // Der ESP32 berechnet die Wasserhöhe aus dem Abstand und schickt sie kurz vorher.
            // Ist der Abstand unplausibel (z. B. 0 mm), ist es die Höhe auch.
            if (groesse == "distance" && !gueltig
                && _letzteHoehe.TryGetValue(geraet, out var hoehe)
                && empfangen - hoehe.Empfangen < TimeSpan.FromSeconds(2))
            {
                await using var korrektur = new NpgsqlCommand(
                    "UPDATE measurement SET valid = false WHERE id = @id", verbindung, transaktion);
                korrektur.Parameters.AddWithValue("id", hoehe.Id);
                await korrektur.ExecuteNonQueryAsync(stop);
            }
        }

        await transaktion.CommitAsync(stop);
        if (hoeheId is { } neu) _letzteHoehe[geraet] = (neu, empfangen);
    }

    private async Task SpeichereOnline(string geraet, bool online, CancellationToken stop)
    {
        await using var befehl = _db.CreateCommand("""
            INSERT INTO device (name, online) VALUES (@name, @online)
            ON CONFLICT (name) DO UPDATE SET online = excluded.online
            """);
        befehl.Parameters.AddWithValue("name", geraet);
        befehl.Parameters.AddWithValue("online", online);
        await befehl.ExecuteNonQueryAsync(stop);
    }

    private async Task SpeichereStatus(string geraet, JsonElement json, DateTime empfangen, CancellationToken stop)
    {
        await using var befehl = _db.CreateCommand("""
            INSERT INTO device (name, last_seen, rssi, firmware, uptime_s)
            VALUES (@name, @zeit, @rssi, @fw, @uptime)
            ON CONFLICT (name) DO UPDATE SET last_seen = excluded.last_seen, rssi = excluded.rssi,
                firmware = excluded.firmware, uptime_s = excluded.uptime_s
            """);
        befehl.Parameters.AddWithValue("name", geraet);
        befehl.Parameters.AddWithValue("zeit", empfangen);
        befehl.Parameters.Add(new NpgsqlParameter<int?>("rssi", (int?)Zahl(json, "rssi")));
        befehl.Parameters.Add(new NpgsqlParameter<string?>("fw",
            json.TryGetProperty("fw", out var fw) && fw.ValueKind == JsonValueKind.String ? fw.GetString() : null));
        befehl.Parameters.Add(new NpgsqlParameter<long?>("uptime", (long?)Zahl(json, "uptime")));
        await befehl.ExecuteNonQueryAsync(stop);
    }

    /// <summary>Zeit vom ESP32. Fehlt sie oder geht seine Uhr falsch, gilt die Empfangszeit des Pi.</summary>
    private static DateTime Messzeit(JsonElement json, DateTime empfangen)
    {
        if (json.TryGetProperty("ts", out var ts) && ts.ValueKind == JsonValueKind.String
            && DateTime.TryParse(ts.GetString(), CultureInfo.InvariantCulture,
                DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out var zeit)
            && (zeit - empfangen).Duration() < TimeSpan.FromMinutes(5))
            return zeit;
        return empfangen;
    }

    private static double? Zahl(JsonElement json, string feld) =>
        json.TryGetProperty(feld, out var wert) && wert.ValueKind == JsonValueKind.Number ? wert.GetDouble() : null;
}
