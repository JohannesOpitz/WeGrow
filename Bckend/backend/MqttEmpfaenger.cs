using System.Text.Json;
using System.Threading.Channels;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using MQTTnet;
using Npgsql;

namespace WeGrow.Backend;

public record Nachricht(string Topic, string Inhalt, DateTime Empfangen);

/// <summary>Empfängt die Nachrichten der ESP32 und gibt sie der Reihe nach an die Datenbank weiter.</summary>
public class MqttEmpfaenger(IConfiguration config, Datenbank db, ILogger<MqttEmpfaenger> log) : BackgroundService
{
    // Puffer für den Fall, dass die Datenbank kurz nicht erreichbar ist
    private readonly Channel<Nachricht> _puffer = Channel.CreateBounded<Nachricht>(
        new BoundedChannelOptions(20_000) { FullMode = BoundedChannelFullMode.DropOldest });

    protected override Task ExecuteAsync(CancellationToken stop) =>
        Task.WhenAll(Empfange(stop), Speichere(stop));

    private async Task Empfange(CancellationToken stop)
    {
        var server = config["Mqtt:Server"]!;
        using var client = new MqttClientFactory().CreateMqttClient();
        var optionen = new MqttClientOptionsBuilder()
            .WithTcpServer(server, config.GetValue<int>("Mqtt:Port"))
            .WithCredentials(config["Mqtt:Benutzer"]!, config["Mqtt:Passwort"] ?? "")
            .WithClientId("wegrow-backend")
            .Build();

        client.ApplicationMessageReceivedAsync += e =>
        {
            _puffer.Writer.TryWrite(new Nachricht(
                e.ApplicationMessage.Topic, e.ApplicationMessage.ConvertPayloadToString() ?? "", DateTime.UtcNow));
            return Task.CompletedTask;
        };

        while (!stop.IsCancellationRequested)
        {
            if (!client.IsConnected)
            {
                try
                {
                    var antwort = await client.ConnectAsync(optionen, stop);
                    if (antwort.ResultCode != MqttClientConnectResultCode.Success)
                        throw new InvalidOperationException($"Anmeldung abgelehnt ({antwort.ResultCode})");
                    await client.SubscribeAsync("farm/#", cancellationToken: stop);
                    log.LogInformation("Mit MQTT-Broker {Server} verbunden", server);
                }
                catch (Exception e) when (!stop.IsCancellationRequested)
                {
                    log.LogWarning("MQTT-Broker nicht erreichbar, neuer Versuch in 5 s: {Fehler}", e.Message);
                }
            }
            await Task.Delay(5000, stop);
        }
    }

    private async Task Speichere(CancellationToken stop)
    {
        await Wiederhole(() => db.RichteEin(stop), stop);
        log.LogInformation("Datenbank bereit");

        await foreach (var nachricht in _puffer.Reader.ReadAllAsync(stop))
        {
            try
            {
                await Wiederhole(() => db.Speichere(nachricht, stop), stop);
            }
            catch (Exception e) when (e is JsonException or PostgresException)
            {
                log.LogWarning("Nachricht auf {Topic} übersprungen: {Fehler}", nachricht.Topic, e.Message);
            }
        }
    }

    /// <summary>Wiederholt eine Aktion, solange die Datenbank nicht erreichbar ist.</summary>
    private async Task Wiederhole(Func<Task> aktion, CancellationToken stop)
    {
        while (true)
        {
            try
            {
                await aktion();
                return;
            }
            // Klassen 22 und 23: Der Inhalt ist falsch, Wiederholen hilft nicht
            catch (NpgsqlException e) when (e is not PostgresException { SqlState: ['2', '2' or '3', ..] })
            {
                log.LogWarning("Datenbankfehler, neuer Versuch in 5 s: {Fehler}", e.Message);
                await Task.Delay(5000, stop);
            }
        }
    }
}
