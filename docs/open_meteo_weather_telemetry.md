# Open-Meteo weather telemetry

The web dashboard's Weather page uses the ESP32-S3 as the HTTPS client. The board fetches a daily series from Open-Meteo, caches the JSON response in PSRAM when available, and exposes the cached data through authenticated, same-origin web-server endpoints. The browser does not call Open-Meteo directly.

## Forecast request template

\`\`\`text
GET https://api.open-meteo.com/v1/forecast
    ?latitude={LATITUDE}
    &longitude={LONGITUDE}
    &daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,precipitation_sum,wind_speed_10m_max,sunrise,sunset
    &past_days=7
    &forecast_days=8
    &timezone={IANA_TIME_ZONE}
    &temperature_unit=celsius
    &wind_speed_unit=kmh
    &precipitation_unit=mm
\`\`\`

Single-line URL template:

\`\`\`text
https://api.open-meteo.com/v1/forecast?latitude={LATITUDE}&longitude={LONGITUDE}&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,precipitation_sum,wind_speed_10m_max,sunrise,sunset&past_days=7&forecast_days=8&timezone={IANA_TIME_ZONE}&temperature_unit=celsius&wind_speed_unit=kmh&precipitation_unit=mm
\`\`\`

\`past_days=7\` requests the seven preceding dates. \`forecast_days=8\` includes today plus seven future dates, making 15 daily entries in total. The previous dates are **archived forecasts**, not guaranteed measurements from a local weather station. Open-Meteo documents the Forecast API as supporting up to 16 forecast days and a configurable past-days window. See the [Weather Forecast API documentation](https://open-meteo.com/en/docs).

The request uses WGS84 latitude/longitude and an IANA time-zone name such as \`Asia/Jakarta\`. No coordinates are inferred from the browser. The Weather page is prefilled with the configured site default (latitude `-7.6103`, longitude `110.877191`, timezone `Asia/Jakarta`); an existing browser-saved site selection takes precedence; the browser keeps that site configuration in its own local storage and re-sends it to the board after sign-in.

## Board API contract

All endpoints below are same-origin and require an authenticated dashboard session.

### Configure or change the forecast location

\`\`\`http
POST /api/weather/location?latitude={LATITUDE}&longitude={LONGITUDE}&timezone={URL_ENCODED_IANA_TIME_ZONE}
\`\`\`

Example:

\`\`\`http
POST /api/weather/location?latitude=-7.8&longitude=110.4&timezone=Asia%2FJakarta
\`\`\`

The endpoint validates the coordinate ranges and time-zone characters, then queues a refresh. It returns \`202 Accepted\`:

\`\`\`json
{"accepted":true,"status":"queued"}
\`\`\`

The request must have no body and must pass the same-origin Origin/Host check.

### Request an immediate refresh

\`\`\`http
POST /api/weather/refresh
\`\`\`

Returns \`202 Accepted\` when a configured location is queued. Returns \`409 Conflict\` with \`location_not_configured\` if no site has been supplied.

### Read the latest cached data

\`\`\`http
GET /api/weather
\`\`\`

Response envelope while waiting:

\`\`\`json
{
  "available": false,
  "configured": true,
  "fetching": true,
  "status": "fetching",
  "latitude": -7.8,
  "longitude": 110.4,
  "timezone": "Asia/Jakarta",
  "updated_ago_s": null,
  "last_error": null,
  "source": "Open-Meteo",
  "data": null
}
\`\`\`

When available, \`data\` contains the Open-Meteo response. Its \`daily\` object includes arrays with matching date indexes:

\`\`\`json
{
  "available": true,
  "configured": true,
  "fetching": false,
  "status": "ready",
  "latitude": -7.8,
  "longitude": 110.4,
  "timezone": "Asia/Jakarta",
  "updated_ago_s": 120,
  "last_error": null,
  "source": "Open-Meteo",
  "data": {
    "daily": {
      "time": ["2026-12-03", "2026-12-04"],
      "weather_code": [3, 61],
      "temperature_2m_max": [31.2, 30.4],
      "temperature_2m_min": [23.1, 22.8],
      "precipitation_probability_max": [20, 70],
      "precipitation_sum": [0.0, 5.2],
      "wind_speed_10m_max": [12.4, 15.1],
      "sunrise": ["2026-12-03T05:20", "2026-12-04T05:20"],
      "sunset": ["2026-12-03T17:48", "2026-12-04T17:48"]
    }
  }
}
\`\`\`

The two dates and values above are illustrative only; actual responses include the requested 15-day time range.

## Firmware behavior

- HTTPS is performed by the \`esp_http_client\` worker task, not in an HTTP request handler. The request uses ESP-IDF's certificate bundle attachment for server verification; certificate validation is not disabled. ESP-IDF documents \`crt_bundle_attach\` for this purpose in its [ESP HTTP Client HTTPS documentation](https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32c6/api-reference/protocols/esp_http_client.html).
- The first request is queued after the location is configured. Automatic refresh defaults to every 60 minutes and is adjustable from 15 to 360 minutes with \`OPEN_METEO_REFRESH_INTERVAL_MINUTES\`. The page also provides manual refresh.
- A failed update leaves the last successful payload available and marks the status \`stale\`; before the first successful update it reports \`error\`.
- The cached location and response are RAM-resident on the board. After a board reboot, a browser with a saved site sends the location again the next time an authenticated user opens Weather.
- Forecast fetching requires an internet-capable Wi-Fi station connection. A phone associated only with the ESP32 access point can still view the board's cached data, but the board itself must have upstream internet access to update it.
- The public Forecast API request shown above does not include an API key. Open-Meteo documents an API key for commercial reserved resources; check its current terms before commercial deployment.

## Kconfig

\`OPEN_METEO_WEATHER_ENABLE\` defaults to enabled only when the web server, Wi-Fi manager, HTTPS client and certificate bundle are enabled. QEMU/virtual profiles without Wi-Fi do not build the weather client.
- The board's wall clock must be set before the HTTPS request (RTC or SNTP). The client refuses to start a request if the system time is still before 2025-01-01 UTC, rather than attempting certificate verification with an invalid epoch.

## Solar telemetry extension

The active firmware request now includes hourly solar/weather data and daily summaries. This solar request supersedes the daily-only template above:

```text
GET https://api.open-meteo.com/v1/forecast
  ?latitude={LATITUDE}
  &longitude={LONGITUDE}
  &hourly=shortwave_radiation,direct_radiation,diffuse_radiation,direct_normal_irradiance,global_tilted_irradiance,temperature_2m,relative_humidity_2m,dew_point_2m,cloud_cover,cloud_cover_low,cloud_cover_mid,cloud_cover_high,precipitation_probability,precipitation,rain,showers,wind_speed_10m,wind_gusts_10m,weather_code,is_day
  &daily=shortwave_radiation_sum,temperature_2m_mean,temperature_2m_max,temperature_2m_min,precipitation_sum,precipitation_probability_max,sunshine_duration,sunrise,sunset,wind_speed_10m_max,cloud_cover_mean,relative_humidity_2m_mean,dew_point_2m_mean,weather_code
  &past_days=7&forecast_days=8
  &timezone={IANA_TIME_ZONE}
  &temperature_unit=celsius&wind_speed_unit=kmh&precipitation_unit=mm
  &tilt=10&azimuth=0
```

The configured panel is fixed-mounted, 580 Wp, tilted 10 degrees, and selected as South-facing. The selected Open-Meteo interactive-documentation azimuth is 0 degrees. Keep the human-facing direction and numeric API value separate in configuration because Open-Meteo's published schema wording has differed from its interactive documentation. Do not silently reinterpret the user's selected direction.

`global_tilted_irradiance` (GTI) and `shortwave_radiation` (GHI) are requested hourly in W/m². For each local date, daily GTI exposure is calculated by summing the hourly preceding-hour means and dividing by 1000:

```text
GTI_kWh_per_m2 = sum(hourly global_tilted_irradiance) / 1000
Gross_panel_reference_kWh = 0.580 kWp * GTI_kWh_per_m2
Estimated_panel_energy_kWh = Gross_panel_reference_kWh * (PR_percent / 100)
```

`OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT` defaults to 100 (ideal reference) and can be lowered as system losses are characterized. The dashboard displays the active PR and applies it to the daily estimate.

At the default PR of 100%, the estimate is an ideal upper reference before real-world losses. Lower PR values account approximately for temperature, controller, wiring, shading, soiling and other losses. It is a weather-based estimate, not measured electrical output or battery charging energy. The browser only calculates a daily GTI value when at least 20 hourly samples for that date are valid.

The worker's response buffer is 64 KiB to accommodate the hourly arrays (a representative 15-day response was about 39 KiB). The dashboard plots today's hourly GHI and GTI and lists daily GTI and gross energy reference for the full 15-date window. The existing location, authentication, HTTPS worker, retry, and QEMU feature-gating behavior remains unchanged. The firmware cache is still RAM-resident; `past_days=7` is archived forecast data, not a persistent local measurement log.
