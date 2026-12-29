-- Datenbankschema WeGrow. Das Backend führt diese Datei bei jedem Start aus.
-- Vorhandene Tabellen, Messwerte und geänderte Grenzwerte bleiben dabei erhalten.

CREATE TABLE IF NOT EXISTS sensor (
    id               integer GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    name             text NOT NULL UNIQUE,
    interface        text NOT NULL,
    calibrated_at    date,              -- leer = noch nicht kalibriert
    calibration_data jsonb
);

-- Zielbereich (warn_*) und Plausibilitätsbereich (plaus_*) je Messgröße
CREATE TABLE IF NOT EXISTS threshold (
    quantity   text PRIMARY KEY,
    label      text NOT NULL,           -- Anzeigename für die Web-App
    unit       text NOT NULL,
    warn_low   double precision,
    warn_high  double precision,
    plaus_low  double precision,
    plaus_high double precision
);

CREATE TABLE IF NOT EXISTS measurement (
    id          bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    "timestamp" timestamptz NOT NULL,
    sensor_id   integer NOT NULL REFERENCES sensor (id),
    quantity    text NOT NULL REFERENCES threshold (quantity),
    value       double precision NOT NULL,
    unit        text NOT NULL,
    valid       boolean NOT NULL        -- false = unplausibel, bleibt aber gespeichert
);
CREATE INDEX IF NOT EXISTS measurement_quantity_time ON measurement (quantity, "timestamp" DESC);

-- Letzter bekannter Zustand jedes ESP32
CREATE TABLE IF NOT EXISTS device (
    name      text PRIMARY KEY,
    online    boolean,
    last_seen timestamptz,
    rssi      integer,
    firmware  text,
    uptime_s  bigint
);

-- Tank-Kalibrierung: gemessener Abstand bei bekannter Füllmenge
CREATE TABLE IF NOT EXISTS tank_calibration (
    liters      double precision PRIMARY KEY CHECK (liters >= 0),
    distance_mm double precision NOT NULL UNIQUE CHECK (distance_mm > 0)
);

INSERT INTO sensor (name, interface, calibrated_at, calibration_data) VALUES
    ('SHT31-D', 'I2C',     NULL, NULL),
    ('DS18B20', '1-Wire',  NULL, NULL),
    ('A0221AU', 'UART',    NULL, NULL),
    ('SEN0161', 'Analog',  NULL, NULL),
    ('DFR0300', 'Analog',  '2026-12-29', '{"kalibriert_mit_ms_cm": 1.413, "kontrolle_soll": 12.88, "kontrolle_ist": 12.66}')
ON CONFLICT (name) DO NOTHING;

-- Zielbereiche für Salat aus dem Mockup der Weboberfläche
INSERT INTO threshold (quantity, label, unit, warn_low, warn_high, plaus_low, plaus_high) VALUES
    ('air_temp',     'Lufttemperatur',        '°C',    16,   26,   -10, 60),
    ('air_humidity', 'Luftfeuchte',           '%',     40,   80,   0,   100),
    ('water_temp',   'Wassertemperatur',      '°C',    16,   24,   0,   50),
    ('ph',           'pH-Wert',               'pH',    5.5,  6.5,  3,   10),
    ('ec',           'EC-Wert',               'mS/cm', 0.8,  1.8,  0,   5),
    ('water_level',  'Wasserhöhe',            'cm',    NULL, NULL, 0,   NULL),
    ('distance',     'Abstand zum Wasser',    'mm',    NULL, NULL, 30,  4500),
    ('ph_raw',       'pH-Rohspannung',        'mV',    NULL, NULL, NULL, NULL),
    ('ec_raw',       'EC-Rohspannung',        'mV',    NULL, NULL, NULL, NULL),
    ('fill_percent', 'Füllstand',             '%',     40,   NULL, 0,   100)
ON CONFLICT (quantity) DO NOTHING;

-- Rechnet einen Abstand in Liter um, linear zwischen den beiden benachbarten
-- Kalibrierpunkten. Außerhalb der gemessenen Punkte ist das Ergebnis leer.
CREATE OR REPLACE FUNCTION tank_liters(abstand double precision) RETURNS double precision
LANGUAGE sql STABLE AS $$
    SELECT CASE WHEN u.distance_mm = o.distance_mm THEN u.liters
                ELSE u.liters + (o.liters - u.liters)
                     * (u.distance_mm - abstand) / (u.distance_mm - o.distance_mm) END
    FROM (SELECT * FROM tank_calibration WHERE distance_mm >= abstand ORDER BY distance_mm LIMIT 1) u,
         (SELECT * FROM tank_calibration WHERE distance_mm <= abstand ORDER BY distance_mm DESC LIMIT 1) o
$$;

-- Neuester Wert je Messgröße mit Zielbereich und Bewertung, gedacht für die Web-App
CREATE OR REPLACE VIEW current_values AS
WITH neueste AS (
    SELECT t.quantity, m."timestamp", m.value, m.valid, s.calibrated_at IS NOT NULL AS calibrated
    FROM threshold t
    CROSS JOIN LATERAL (SELECT * FROM measurement
                        WHERE quantity = t.quantity ORDER BY "timestamp" DESC, id DESC LIMIT 1) m
    JOIN sensor s ON s.id = m.sensor_id
    UNION ALL
    SELECT 'fill_percent', d."timestamp",
           100 * tank_liters(d.value) / (SELECT max(liters) FROM tank_calibration), d.valid, true
    FROM (SELECT * FROM measurement
          WHERE quantity = 'distance' ORDER BY "timestamp" DESC, id DESC LIMIT 1) d
    WHERE tank_liters(d.value) IS NOT NULL
)
SELECT n.quantity, t.label, round(n.value::numeric, 2) AS value, t.unit,
       t.warn_low, t.warn_high,
       CASE WHEN NOT n.valid             THEN 'unplausibel'
            WHEN n.value < t.warn_low    THEN 'zu niedrig'
            WHEN n.value > t.warn_high   THEN 'zu hoch'
            WHEN t.warn_low IS NULL AND t.warn_high IS NULL THEN 'kein Zielbereich'
            ELSE 'ok' END AS status,
       n.calibrated, n."timestamp"
FROM neueste n JOIN threshold t USING (quantity);
