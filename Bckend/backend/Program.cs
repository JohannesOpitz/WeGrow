using WeGrow.Backend;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;

var builder = Host.CreateApplicationBuilder(new HostApplicationBuilderSettings
{
    Args = args,
    ContentRootPath = AppContext.BaseDirectory
});

// Passwörter stehen getrennt vom Code, installieren.sh legt die Datei an
builder.Configuration.AddJsonFile(
    Environment.GetEnvironmentVariable("WEGROW_PASSWOERTER") ?? "/etc/wegrow/passwoerter.json",
    optional: true);

builder.Services.AddSystemd();
builder.Services.AddSingleton<Datenbank>();
builder.Services.AddHostedService<MqttEmpfaenger>();

builder.Build().Run();
