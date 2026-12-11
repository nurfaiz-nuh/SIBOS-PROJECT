  function readWeatherLocation() {
    try {
      const saved = JSON.parse(storageGet(WEATHER_LOCATION_STORAGE_KEY) || "null");
      if (saved && Number.isFinite(Number(saved.latitude)) &&
          Number.isFinite(Number(saved.longitude))) {
        return {
          latitude: Number(saved.latitude),
          longitude: Number(saved.longitude),
          timezone: typeof saved.timezone === "string" ? saved.timezone : "Asia/Jakarta"
        };
      }
    } catch (_) { /* Use the configured site default below. */ }
    return {...WEATHER_DEFAULT_LOCATION};
  }

  function loadWeatherLocationForm() {
    const saved = readWeatherLocation();
    const latitude = $("#weather-latitude");
    const longitude = $("#weather-longitude");
    const timezone = $("#weather-timezone");
    if (saved) {
      latitude.value = String(saved.latitude);
      longitude.value = String(saved.longitude);
      timezone.value = saved.timezone;
    } else if (!timezone.value) {
      timezone.value = "Asia/Jakarta";
    }
  }

  function weatherSetStatus(message, tone = "") {
    const element = $("#weather-state");
    if (!element) return;
    element.replaceChildren(document.createElement("i"), document.createTextNode(translateValue(message)));
    element.classList.remove("online", "error", "restored", "status-na");
    element.classList.add(tone || "status-na");
  }

  function weatherNumber(value, decimals = 1) {
    const number = Number(value);
    return value === null || value === undefined || !Number.isFinite(number)
      ? "--" : number.toFixed(decimals);
  }

  function weatherTime(value) {
    if (typeof value !== "string" || value.length < 16) return "--:--";
    return value.slice(11, 16);
  }

  function weatherCurrentLocalHour(timezone) {
    const zone = typeof timezone === "string" && timezone ? timezone : "UTC";
    try {
      const parts = new Intl.DateTimeFormat("en-CA", {
        timeZone: zone, year: "numeric", month: "2-digit", day: "2-digit",
        hour: "2-digit", hourCycle: "h23"
      }).formatToParts(new Date());
      const values = Object.fromEntries(parts.map(part => [part.type, part.value]));
      if (values.year && values.month && values.day && values.hour) {
        return {
          key: values.year + "-" + values.month + "-" + values.day + "T" + values.hour,
          date: values.year + "-" + values.month + "-" + values.day
        };
      }
    } catch (_) { /* Fall through to a UTC clock if the time zone is unavailable. */ }
    const now = new Date().toISOString();
    return {key: now.slice(0, 13), date: now.slice(0, 10)};
  }

  function weatherHourLabel(timestamp, currentDate, locale) {
    const time = weatherTime(timestamp);
    const date = typeof timestamp === "string" ? timestamp.slice(0, 10) : "";
    if (!date || date === currentDate) return time;
    const parsed = new Date(date + "T12:00:00Z");
    const day = Number.isNaN(parsed.getTime()) ? date :
      new Intl.DateTimeFormat(locale, {timeZone: "UTC", weekday: "short"}).format(parsed);
    return day + " " + time;
  }

  function weatherConditionIcon(code, timestamp) {
    const hour = Number(typeof timestamp === "string" ? timestamp.slice(11, 13) : 12);
    if (hour >= 5 && hour < 7) return {symbol:"🌅", label:"Sunrise"};
    if (hour >= 17 && hour < 19 && Number(code) <= 3) return {symbol:"🌇", label:"Sunset"};
    const value = Number(code);
    if (value === 0) return {symbol: hour >= 19 || hour < 5 ? "🌙" : "☀️", label:"Clear sky"};
    if (value <= 2) return {symbol:"🌤️", label:"Partly cloudy"};
    if (value === 3) return {symbol:"☁️", label:"Overcast"};
    if (value === 45 || value === 48) return {symbol:"🌫️", label:"Fog"};
    if (value >= 51 && value <= 57) return {symbol:"🌦️", label:"Drizzle"};
    if (value >= 61 && value <= 67) return {symbol: value >= 65 ? "🌧️" : "🌦️", label: value >= 65 ? "Heavy rain" : "Rain"};
    if (value >= 71 && value <= 77 || value >= 85 && value <= 86) return {symbol:"🌨️", label:"Snow"};
    if (value >= 80 && value <= 82) return {symbol: value === 82 ? "🌧️" : "🌦️", label: value === 82 ? "Heavy showers" : "Rain showers"};
    if (value >= 95) return {symbol:"⛈️", label:"Thunderstorm"};
    return {symbol:"🌥️", label:"Variable conditions"};
  }

  function renderWeatherHourlyRain(hourly, timezone) {
    const body = $("#weather-hourly-rain-body");
    const count = $("#weather-hour-count");
    if (!body || !count) return;
    body.replaceChildren();

    if (!hourly || !Array.isArray(hourly.time)) {
      const card = document.createElement("article");
      card.className = "weather-hour-card weather-hour-card-empty";
      card.textContent = translateValue("Waiting for hourly forecast data");
      body.append(card);
      count.textContent = translateValue("24 HOURS");
      return;
    }

    const localClock = weatherCurrentLocalHour(timezone);
    const indexes = hourly.time.map((timestamp, index) =>
      typeof timestamp === "string" && timestamp.length >= 13 &&
      timestamp.slice(0, 13) > localClock.key ? index : -1
    ).filter(index => index >= 0).slice(0, 24);

    if (indexes.length === 0) {
      const card = document.createElement("article");
      card.className = "weather-hour-card weather-hour-card-empty";
      card.textContent = translateValue("Waiting for hourly forecast data");
      body.append(card);
      count.textContent = translateValue("0 HOURS");
      return;
    }

    const locale = state.language === "id" ? "id-ID" : "en-US";
    indexes.forEach(index => {
      const timestamp = hourly.time[index];
      const condition = weatherConditionIcon(hourly.weather_code?.[index], timestamp);
      const probability = hourly.precipitation_probability?.[index];
      const precipitation = hourly.precipitation?.[index];
      const rain = hourly.rain?.[index];
      const showers = hourly.showers?.[index];
      const cloud = hourly.cloud_cover?.[index];
      const humidity = hourly.relative_humidity_2m?.[index];
      const card = document.createElement("article");
      card.className = "weather-hour-card";
      const top = document.createElement("div");
      top.className = "weather-hour-card-top";
      const time = document.createElement("strong");
      time.className = "weather-hour-time";
      time.textContent = weatherHourLabel(timestamp, localClock.date, locale);
      const localTag = document.createElement("span");
      localTag.className = "weather-hour-local";
      localTag.textContent = translateValue("LOCAL");
      top.append(time, localTag);

      const icon = document.createElement("div");
      icon.className = "weather-hour-icon";
      icon.setAttribute("role", "img");
      icon.setAttribute("aria-label", translateValue(condition.label));
      icon.textContent = condition.symbol;

      const label = document.createElement("div");
      label.className = "weather-hour-condition";
      label.textContent = weatherCondition(hourly.weather_code?.[index]);

      const chance = document.createElement("div");
      chance.className = "weather-hour-chance";
      const chanceValue = document.createElement("strong");
      const chancePercent = Math.max(0, Math.min(100, Number(probability) || 0));
      chanceValue.style.color = `color-mix(in srgb, var(--accent) ${chancePercent}%, #fff)`;
      chanceValue.textContent = weatherNumber(probability, 0) + "%";
      const chanceLabel = document.createElement("span");
      chanceLabel.textContent = translateValue("rain chance");
      chance.append(chanceValue, chanceLabel);

      const chanceLine = document.createElement("div");
      chanceLine.className = "weather-hour-rain-line";
      const chanceFill = document.createElement("i");
      chanceFill.style.width = Math.max(0, Math.min(100, Number(probability) || 0)) + "%";
      chanceLine.append(chanceFill);

      const rainRow = document.createElement("div");
      rainRow.className = "weather-hour-rain-amount";
      const rainLabel = document.createElement("span");
      rainLabel.textContent = translateValue("Rain");
      const rainValue = document.createElement("strong");
      rainValue.textContent = weatherNumber(rain, 1) + " mm";
      rainRow.append(rainLabel, rainValue);

      const details = document.createElement("div");
      details.className = "weather-hour-details";
      details.innerHTML = "<span>☁ " + weatherNumber(cloud, 0) + "%</span><span>💧 " + weatherNumber(humidity, 0) + "% RH</span>";
      card.append(top, icon, label, chance, chanceLine, rainRow, details);
      body.append(card);
    });
    count.textContent = translateValue(indexes.length + " HOURS");
  }

  function weatherCondition(code) {
    const labels = {
      0:"Clear sky",1:"Mainly clear",2:"Partly cloudy",3:"Overcast",
      45:"Fog",48:"Depositing rime fog",51:"Light drizzle",
      53:"Moderate drizzle",55:"Dense drizzle",56:"Freezing drizzle",
      57:"Dense freezing drizzle",61:"Slight rain",63:"Moderate rain",
      65:"Heavy rain",66:"Light freezing rain",67:"Heavy freezing rain",
      71:"Slight snow fall",73:"Moderate snow fall",75:"Heavy snow fall",
      77:"Snow grains",80:"Slight rain showers",81:"Moderate rain showers",
      82:"Violent rain showers",85:"Slight snow showers",86:"Heavy snow showers",
      95:"Thunderstorm",96:"Thunderstorm with slight hail",
      99:"Thunderstorm with heavy hail"
    };
    return translateValue(labels[Number(code)] || "Unknown condition");
  }

  function weatherDailySolarExposure(hourly, date) {
    if (!hourly || !Array.isArray(hourly.time) || !Array.isArray(hourly.global_tilted_irradiance)) return null;
    let sumWh = 0, validHours = 0;
    hourly.time.forEach((timestamp, index) => {
      const value = hourly.global_tilted_irradiance[index];
      if (typeof timestamp === "string" && timestamp.slice(0, 10) === date && typeof value === "number" && Number.isFinite(value)) {
        sumWh += value; validHours += 1;
      }
    });
    return validHours >= 20 ? sumWh / 1000 : null;
  }

  function renderWeatherSolarChart(hourly, date) {
    const ghiPath = $("#weather-ghi-line"), gtiPath = $("#weather-gti-line");
    const empty = $("#weather-solar-chart-empty");
    if (!hourly || !Array.isArray(hourly.time)) {
      ghiPath.setAttribute("d", ""); gtiPath.setAttribute("d", ""); empty.hidden = false; return;
    }
    const indexes = hourly.time.map((time, index) => typeof time === "string" && time.slice(0, 10) === date ? index : -1).filter(index => index >= 0);
    const ghi = indexes.map(index => hourly.shortwave_radiation?.[index]);
    const gti = indexes.map(index => hourly.global_tilted_irradiance?.[index]);
    const all = ghi.concat(gti).filter(value => typeof value === "number" && Number.isFinite(value));
    if (indexes.length < 12 || all.length < 12) {
      ghiPath.setAttribute("d", ""); gtiPath.setAttribute("d", ""); empty.hidden = false; return;
    }
    const maximum = Math.max(100, ...all);
    const makePath = values => {
      let path = "", connected = false;
      values.forEach((value, index) => {
        if (typeof value !== "number" || !Number.isFinite(value)) { connected = false; return; }
        const x = indexes.length <= 1 ? 0 : index / (indexes.length - 1) * 900;
        const y = 220 - Math.max(0, value) / maximum * 195;
        path += (connected ? " L" : "M") + x.toFixed(1) + " " + y.toFixed(1); connected = true;
      });
      return path;
    };
    ghiPath.setAttribute("d", makePath(ghi)); gtiPath.setAttribute("d", makePath(gti)); empty.hidden = true;
  }

  function renderWeather(data) {
    state.weather = data;
    const available = data && data.available === true &&
      data.data && data.data.daily && Array.isArray(data.data.daily.time) &&
      data.data.hourly && Array.isArray(data.data.hourly.time);
    if (!available) {
      const status = data && data.status ? data.status.replace(/_/g, " ").toUpperCase() : "WAITING";
      weatherSetStatus(status, data && data.status === "error" ? "error" : "");
      $("#weather-updated").textContent = data && data.last_error
        ? translateValue("LAST REQUEST FAILED") : translateValue("NOT UPDATED");
      $("#weather-gti").textContent = "--";
      $("#weather-energy").textContent = "--";
      renderWeatherSolarChart(null, "");
      renderWeatherHourlyRain(null, null);
      if (data && data.status === "not_configured") {
        $("#weather-today-title").textContent = translateValue("Set a forecast location");
      }
      return;
    }

    const daily = data.data.daily;
    const hourly = data.data.hourly;
    renderWeatherHourlyRain(hourly, data.data.timezone || readWeatherLocation()?.timezone || "UTC");
    const panelWp = Number(data.solar_config?.panel_rated_power_wp) || 580;
    const panelKwp = panelWp / 1000;
    const panelPrPercent = Number(data.solar_config?.performance_ratio_percent) || 100;
    const panelPr = panelPrPercent / 100;
    $("#weather-panel-wp").textContent = String(panelWp);
    $("#weather-panel-tilt").textContent = String(data.solar_config?.panel_tilt_deg ?? 10);
    $("#weather-panel-direction").textContent = translateValue(data.solar_config?.panel_direction || "South");
    $("#weather-panel-azimuth").textContent = String(data.solar_config?.panel_azimuth_deg ?? 0);
    $("#weather-panel-pr").textContent = String(panelPrPercent);
    $("#weather-energy-foot").textContent = panelWp + " Wp · PR " + panelPrPercent + "%";
    const count = daily.time.length;
    const todayIndex = count >= 8 ? 7 : Math.min(0, count - 1);
    const todayGti = weatherDailySolarExposure(hourly, daily.time[todayIndex]);
    const todayGrossEnergy = todayGti === null ? null : todayGti * panelKwp * panelPr;
    const code = daily.weather_code && daily.weather_code[todayIndex];
    $("#weather-today-title").textContent = weatherCondition(code);
    $("#weather-high").textContent = weatherNumber(daily.temperature_2m_max?.[todayIndex]);
    $("#weather-low").textContent = weatherNumber(daily.temperature_2m_min?.[todayIndex]);
    $("#weather-rain-probability").textContent = weatherNumber(
      daily.precipitation_probability_max?.[todayIndex], 0);
    $("#weather-precipitation").textContent = weatherNumber(
      daily.precipitation_sum?.[todayIndex]);
    $("#weather-wind").textContent = weatherNumber(
      daily.wind_speed_10m_max?.[todayIndex]);
    $("#weather-sunrise").textContent = weatherTime(daily.sunrise?.[todayIndex]);
    $("#weather-sunset").textContent = weatherTime(daily.sunset?.[todayIndex]);
    $("#weather-code").textContent = Number.isFinite(Number(code)) ? String(code) : "--";
    $("#weather-gti").textContent = weatherNumber(todayGti, 2);
    $("#weather-energy").textContent = weatherNumber(todayGrossEnergy, 2);
    renderWeatherSolarChart(hourly, daily.time[todayIndex]);
    $("#weather-count").textContent = translateValue(count + " DAYS");
    $("#weather-updated").textContent = data.updated_ago_s === null
      ? translateValue(data.cache_restored ? "RESTORED FROM SD CARD" : "UPDATED")
      : translateValue("UPDATED " + Math.max(0, Math.floor(Number(data.updated_ago_s) / 60)) + " MIN AGO");
    if (data.status === "stale" && data.cache_restored) {
      weatherSetStatus("STALE · SD CACHE", "restored");
    } else if (data.status === "stale") {
      weatherSetStatus("STALE FORECAST", "error");
    } else if (data.cache_restored) {
      weatherSetStatus("RESTORED · SD CACHE", "restored");
    } else {
      weatherSetStatus("FORECAST AVAILABLE", "online");
    }

    const list = $("#weather-daily-list");
    list.replaceChildren();
    const locale = state.language === "id" ? "id-ID" : "en-US";
    const dailyGrossEnergies = daily.time.map(date => {
      const gti = weatherDailySolarExposure(hourly, date);
      return gti === null ? null : gti * panelKwp * panelPr;
    });
    const validGrossEnergies = dailyGrossEnergies.filter(value =>
      typeof value === "number" && Number.isFinite(value) && value >= 0);
    const maxGrossEnergy = validGrossEnergies.length ? Math.max(...validGrossEnergies) : 0;
    daily.time.forEach((date, index) => {
      const type = index < todayIndex ? "history" : index === todayIndex ? "today" : "future";
      const row = document.createElement("article");
      row.className = "weather-day " + type;
      const day = document.createElement("div");
      day.className = "weather-day-top";
      const dateLabel = document.createElement("strong");
      const parsedDate = new Date(date + "T12:00:00Z");
      dateLabel.textContent = Number.isNaN(parsedDate.getTime()) ? date :
        new Intl.DateTimeFormat(locale, {timeZone:"UTC", weekday:"short", month:"short", day:"numeric"}).format(parsedDate);
      const category = document.createElement("small");
      category.className = "weather-day-type";
      category.textContent = translateValue(type === "history" ? "PREVIOUS" : type === "today" ? "TODAY" : "FORECAST");
      day.append(dateLabel, category);

      const dayGti = weatherDailySolarExposure(hourly, date);
      const dayGrossEnergy = dailyGrossEnergies[index];
      const energyRatio = dayGrossEnergy === null || maxGrossEnergy <= 0
        ? null : Math.max(0, Math.min(1, dayGrossEnergy / maxGrossEnergy));
      if (energyRatio !== null) row.style.setProperty("--energy-hue", String(8 + energyRatio * 112));
      const energyStage = document.createElement("div");
      energyStage.className = "weather-day-bar-stage";
      const energyBar = document.createElement("div");
      energyBar.className = "weather-day-energy" + (energyRatio === null ? " no-data" : "");
      energyBar.setAttribute("role", "img");
      energyBar.setAttribute("aria-label", translateValue("Estimated gross energy") + ": " +
        (dayGrossEnergy === null ? translateValue("unavailable") : weatherNumber(dayGrossEnergy, 2) + " kWh"));
      if (energyRatio !== null) {
        energyBar.style.setProperty("--energy-hue", String(8 + energyRatio * 112));
        energyBar.style.setProperty("--energy-height", Math.round(47 + energyRatio * 72) + "px");
      }
      const energyLabel = document.createElement("span");
      energyLabel.className = "weather-day-energy-label";
      energyLabel.textContent = translateValue("GROSS ENERGY");
      const energyValue = document.createElement("strong");
      energyValue.className = "weather-day-energy-value";
      energyValue.textContent = dayGrossEnergy === null ? "-- kWh" : weatherNumber(dayGrossEnergy, 2) + " kWh";
      energyBar.append(energyLabel, energyValue);
      energyStage.append(energyBar);

      const values = document.createElement("div");
      values.className = "weather-day-values";
      const ghiMj = daily.shortwave_radiation_sum?.[index];
      const dayGhi = typeof ghiMj === "number" && Number.isFinite(ghiMj) ? ghiMj / 3.6 : null;
      const valueItems = [
        ["PANEL GTI", weatherNumber(dayGti, 2) + " kWh/m²"],
        ["HORIZONTAL GHI", weatherNumber(dayGhi, 2) + " kWh/m²"],
        ["GROSS ENERGY", weatherNumber(dayGrossEnergy, 2) + " kWh"],
        ["HIGH / LOW", weatherNumber(daily.temperature_2m_max?.[index]) + "° / " +
          weatherNumber(daily.temperature_2m_min?.[index]) + "°C"],
        ["RAIN CHANCE", weatherNumber(daily.precipitation_probability_max?.[index], 0) + "%"],
        ["RAIN TOTAL", weatherNumber(daily.precipitation_sum?.[index]) + " mm"],
        ["WIND", weatherNumber(daily.wind_speed_10m_max?.[index]) + " km/h"]
      ];
      valueItems.forEach(([label, value]) => {
        const item = document.createElement("span");
        const itemLabel = document.createElement("small");
        itemLabel.textContent = translateValue(label);
        const itemValue = document.createElement("strong");
        itemValue.textContent = value;
        item.append(itemLabel, itemValue);
        values.append(item);
      });
      values.classList.add("weather-day-metrics");
      row.append(day, energyStage, values);
      list.append(row);
    });
  }

  async function refreshWeather() {
    if (!state.auth.authenticated || state.weatherPending) return;
    state.weatherPending = true;
    try {
      const data = await requestJson("/api/weather");
      renderWeather(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      weatherSetStatus("WEATHER API UNAVAILABLE", "error");
      $("#weather-updated").textContent = translateValue(error.message || "REQUEST FAILED");
    } finally {
      state.weatherPending = false;
    }
  }

  async function configureWeatherLocation() {
    if (state.weatherConfigPending) return;
    const latitude = Number($("#weather-latitude").value);
    const longitude = Number($("#weather-longitude").value);
    const timezone = $("#weather-timezone").value.trim();
    if (!Number.isFinite(latitude) || latitude < -90 || latitude > 90 ||
        !Number.isFinite(longitude) || longitude < -180 || longitude > 180 ||
        !/^[A-Za-z0-9_+/-]{1,48}$/.test(timezone)) {
      showToast(translateValue("Enter valid coordinates and an IANA time zone."));
      return;
    }

    const location = {latitude, longitude, timezone};
    storageSet(WEATHER_LOCATION_STORAGE_KEY, JSON.stringify(location));
    const query = new URLSearchParams({
      latitude: String(latitude), longitude: String(longitude), timezone
    });
    state.weatherConfigPending = true;
    $("#weather-save-location").disabled = true;
    weatherSetStatus("SENDING LOCATION");
    try {
      await requestJson("/api/weather/location?" + query.toString(), {method:"POST"});
      state.weatherLocationSent = true;
      weatherSetStatus("LOCATION ACCEPTED");
      showToast(translateValue("Weather location saved. Forecast request queued."));
      window.setTimeout(refreshWeather, 1200);
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else {
        weatherSetStatus("LOCATION REJECTED", "error");
        showToast(translateValue(error.message || "Could not set weather location."));
      }
    } finally {
      state.weatherConfigPending = false;
      $("#weather-save-location").disabled = false;
    }
  }

  async function requestWeatherRefresh() {
    if (state.weatherConfigPending) return;
    state.weatherConfigPending = true;
    $("#weather-refresh-button").disabled = true;
    try {
      await requestJson("/api/weather/refresh", {method:"POST"});
      weatherSetStatus("REFRESH QUEUED");
      window.setTimeout(refreshWeather, 1200);
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else showToast(translateValue(error.message || "Weather refresh could not be queued."));
    } finally {
      state.weatherConfigPending = false;
      $("#weather-refresh-button").disabled = false;
    }
  }

  function enterWeatherPage() {
    loadWeatherLocationForm();
    if (!state.weatherLocationSent) {
      const saved = readWeatherLocation();
      if (saved) {
        $("#weather-latitude").value = String(saved.latitude);
        $("#weather-longitude").value = String(saved.longitude);
        $("#weather-timezone").value = saved.timezone;
        void configureWeatherLocation();
      } else {
        void refreshWeather();
      }
    } else {
      void refreshWeather();
    }
  }

