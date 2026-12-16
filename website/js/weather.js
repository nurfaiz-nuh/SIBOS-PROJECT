  const WEATHER_CHART_SERIES = [
    {key:"global_tilted_irradiance", label:"GTI", min:0, max:1200, color:"#A855F7"},
    {key:"shortwave_radiation", label:"GHI", min:0, max:1200, color:"#EC4899"},
    {key:"temperature_2m", label:"TEMP", min:-10, max:50, color:"#EF4444"},
    {key:"wind_speed_10m", label:"WIND", min:0, max:100, color:"#F97316"},
    {key:"relative_humidity_2m", label:"RH", min:0, max:100, color:"#CA8A04"},
    {key:"precipitation_probability", label:"RAIN%", min:0, max:100, color:"#22C55E"},
    {key:"precipitation", label:"PRECIP", min:0, max:20, color:"#3B82F6"}
  ];
  const WEATHER_CHART_START_OFFSETS = [-15, -7, 0];
  const WEATHER_CHART_WINDOW_HOURS = 15 * 24;
  const WEATHER_CHART_WINDOW_DAYS = WEATHER_CHART_WINDOW_HOURS / 24;
  const WEATHER_CHART_HEIGHT = 250;
  const WEATHER_CHART_PLOT_TOP = 15;
  const WEATHER_CHART_PLOT_BOTTOM = 218;
  const WEATHER_CHART_INSET = 40;
  const WEATHER_CHART_SPAN = 920;
  const weatherChartState = {
    hourly:null, dailyDates:[], todayDate:"", todayDailyIndex:-1,
    todayHourlyIndex:-1, windowStarts:[0,0,0], windowIndex:1,
    viewportWidth:0, step:0, resizeObserver:null,
    visible:Object.fromEntries(WEATHER_CHART_SERIES.map(series => [series.key, true])),
    touchStart:null
  };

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

      const weatherRow = document.createElement("div");
      weatherRow.className = "weather-hour-weather-row";
      const icon = document.createElement("div");
      icon.className = "weather-hour-icon";
      icon.setAttribute("role", "img");
      icon.setAttribute("aria-label", translateValue(condition.label));
      icon.textContent = condition.symbol;

      const temperature = document.createElement("strong");
      temperature.className = "weather-hour-temperature";
      const temperatureValue = hourly.temperature_2m?.[index];
      temperature.textContent = weatherNumber(temperatureValue, 0) + "°C";
      const temperatureValid = typeof temperatureValue === "number" &&
        Number.isFinite(temperatureValue);
      const temperatureHeat = temperatureValid
        ? Math.max(0, Math.min(1, (temperatureValue - 23) / 7)) : 0;
      temperature.style.color =
        `color-mix(in srgb, var(--weather-temp-hot-color) ${Math.round(temperatureHeat * 100)}%, var(--text))`;
      weatherRow.append(icon, temperature);

      const label = document.createElement("div");
      label.className = "weather-hour-condition";
      label.textContent = weatherCondition(hourly.weather_code?.[index]);

      const chance = document.createElement("div");
      chance.className = "weather-hour-chance";
      const chanceValue = document.createElement("strong");
      const chancePercent = Math.max(0, Math.min(100, Number(probability) || 0));
      chanceValue.style.color = `color-mix(in srgb, var(--weather-rain-accent) ${chancePercent}%, var(--text))`;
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
      card.append(top, weatherRow, label, chance, chanceLine, rainRow, details);
      body.append(card);
    });
    count.textContent = translateValue(indexes.length + " HOURS");
  }

  const WEBSITE_WEATHER_GLYPH_TEST_ITEMS = [
    {symbol:"☀️", label:"Clear sky"},
    {symbol:"🌙", label:"Clear sky at night"},
    {symbol:"🌅", label:"Sunrise"},
    {symbol:"🌇", label:"Sunset"},
    {symbol:"🌤️", label:"Partly cloudy"},
    {symbol:"☁️", label:"Overcast"},
    {symbol:"🌫️", label:"Fog"},
    {symbol:"🌦️", label:"Drizzle"},
    {symbol:"🌧️", label:"Heavy rain"},
    {symbol:"🌨️", label:"Snow"},
    {symbol:"⛈️", label:"Thunderstorm"},
    {symbol:"🌥️", label:"Variable conditions"}
  ];
  const WEBSITE_WEATHER_NAV_TEST_STEPS = [
    {code:0, time:"2000-01-01T12:00"}, /* sun */
    {code:0, time:"2000-01-01T23:00"}, /* moon */
    {code:2, time:"2000-01-01T12:00"}, /* cloud-sun */
    {code:2, time:"2000-01-01T23:00"}, /* cloud-moon */
    {code:3, time:"2000-01-01T12:00"}, /* cloud */
    {code:45, time:"2000-01-01T12:00"}, /* smog */
    {code:51, time:"2000-01-01T12:00"}, /* cloud-rain */
    {code:65, time:"2000-01-01T12:00"}, /* cloud-showers-heavy */
    {code:71, time:"2000-01-01T12:00"}, /* snowflake */
    {code:95, time:"2000-01-01T12:00"}  /* cloud-bolt */
  ];

  function weatherTestTimestampInZone(date, timezone) {
    try {
      const parts = Object.fromEntries(new Intl.DateTimeFormat("en-CA", {
        timeZone: timezone, year:"numeric", month:"2-digit", day:"2-digit",
        hour:"2-digit", hourCycle:"h23"
      }).formatToParts(date).map(part => [part.type, part.value]));
      return parts.year + "-" + parts.month + "-" + parts.day +
        "T" + parts.hour + ":00";
    } catch (_) {
      return date.toISOString().slice(0, 13) + ":00";
    }
  }

  function makeWebsiteWeatherGlyphTestData(timezone) {
    const hourly = {
      time:[], weather_code:[], temperature_2m:[],
      precipitation_probability:[], precipitation:[], rain:[], showers:[],
      cloud_cover:[], relative_humidity_2m:[]
    };
    const demoCodes = [0,2,3,45,51,61,65,71,80,82,95,1];
    for (let offset = 1; offset <= 24; offset++) {
      hourly.time.push(weatherTestTimestampInZone(
        new Date(Date.now() + offset * 3600000), timezone));
      hourly.weather_code.push(demoCodes[(offset - 1) % demoCodes.length]);
      hourly.temperature_2m.push(22 + (offset % 9));
      hourly.precipitation_probability.push((offset * 13) % 101);
      hourly.precipitation.push((offset % 4) * 0.4);
      hourly.rain.push((offset % 3) * 0.3);
      hourly.showers.push((offset % 5) * 0.2);
      hourly.cloud_cover.push((offset * 17) % 101);
      hourly.relative_humidity_2m.push(55 + (offset * 7) % 45);
    }
    return hourly;
  }

  function updateWebsiteWeatherGlyphTest() {
    if (!WEBSITE_ICON_GLYPH_TEST_MODE) return;

    const navStep = WEBSITE_WEATHER_NAV_TEST_STEPS[
      websiteIconGlyphTestStep % WEBSITE_WEATHER_NAV_TEST_STEPS.length];
    updateWeatherNavIcon(navStep.code, navStep.time);

    const body = $("#weather-hourly-rain-body");
    if (!body) return;
    const timezone = readWeatherLocation()?.timezone || "Asia/Jakarta";
    if (body.querySelectorAll(".weather-hour-card").length !== 24) {
      renderWeatherHourlyRain(makeWebsiteWeatherGlyphTestData(timezone), timezone);
    }

    const cards = $$(".weather-hour-card", body);
    cards.forEach((card, index) => {
      const item = WEBSITE_WEATHER_GLYPH_TEST_ITEMS[
        (websiteIconGlyphTestStep + index) %
          WEBSITE_WEATHER_GLYPH_TEST_ITEMS.length];
      const icon = $(".weather-hour-icon", card);
      const label = $(".weather-hour-condition", card);
      if (icon) {
        icon.textContent = item.symbol;
        icon.setAttribute("aria-label", translateValue(item.label));
      }
      if (label) label.textContent = translateValue(item.label);
    });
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

  function weatherNavIconClass(code, timestamp) {
    if (code === null || code === undefined || code === "") return "fa-cloud";
    const value = Number(code);
    if (!Number.isFinite(value)) return "fa-cloud";

    const hour = Number(typeof timestamp === "string"
      ? timestamp.slice(11, 13) : 12);
    const night = hour >= 19 || hour < 5;

    if (value === 0) return night ? "fa-moon" : "fa-sun";
    if (value === 1 || value === 2) {
      return night ? "fa-cloud-moon" : "fa-cloud-sun";
    }
    if (value === 3) return "fa-cloud";
    if (value === 45 || value === 48) return "fa-smog";
    if (value >= 51 && value <= 57) return "fa-cloud-rain";
    if (value >= 61 && value <= 67) {
      return value >= 65 ? "fa-cloud-showers-heavy" : "fa-cloud-rain";
    }
    if ((value >= 71 && value <= 77) ||
        (value >= 85 && value <= 86)) return "fa-snowflake";
    if (value >= 80 && value <= 82) {
      return value === 82 ? "fa-cloud-showers-heavy" : "fa-cloud-rain";
    }
    if (value >= 95) return "fa-cloud-bolt";
    return "fa-cloud";
  }

  function updateWeatherNavIcon(code, timestamp) {
    const icon = $(".nav-weather-icon");
    if (!icon) return;

    const hasCurrentCode = code !== null && code !== undefined &&
      code !== "" && Number.isFinite(Number(code));
    icon.className = "nav-weather-icon fa-solid " +
      weatherNavIconClass(code, timestamp);

    const link = $('[data-page-target="weather"]');
    if (link) {
      link.title = hasCurrentCode
        ? weatherCondition(code)
        : translateValue("Weather conditions unavailable");
    }
  }

  function weatherCurrentHourIndex(hourly, timezone) {
    if (!hourly || !Array.isArray(hourly.time)) return -1;
    const current = weatherCurrentLocalHour(timezone);
    let previousIndex = -1;

    for (let index = 0; index < hourly.time.length; index++) {
      const timestamp = hourly.time[index];
      if (typeof timestamp !== "string" || timestamp.length < 13) continue;
      const hourKey = timestamp.slice(0, 13);
      if (hourKey === current.key) return index;
      if (timestamp.slice(0, 10) === current.date &&
          hourKey < current.key) {
        previousIndex = index;
      }
    }
    return previousIndex;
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

  function weatherChartClamp(value, minimum, maximum) {
    return Math.max(minimum, Math.min(maximum, value));
  }

  function weatherChartHasFiniteValues(hourly, key) {
    const values = hourly && hourly[key];
    return Array.isArray(values) && values.some(value =>
      typeof value === "number" && Number.isFinite(value));
  }

  function weatherChartUpdateEmpty() {
    const empty = $("#weather-trend-empty");
    const svg = $("#weather-trend-svg");
    if (!empty || !svg) return;
    const anyData = WEATHER_CHART_SERIES.some(series =>
      weatherChartHasFiniteValues(weatherChartState.hourly, series.key));
    const anyVisible = WEATHER_CHART_SERIES.some(series =>
      weatherChartState.visible[series.key] &&
      weatherChartHasFiniteValues(weatherChartState.hourly, series.key));
    empty.textContent = translateValue(anyData
      ? "Select a metric to display"
      : "Waiting for hourly weather data");
    empty.hidden = anyVisible;
    svg.style.visibility = anyVisible ? "visible" : "hidden";
  }

  function weatherChartSupportsAllWindows() {
    const times = weatherChartState.hourly && weatherChartState.hourly.time;
    /* The right-hand window ends at hour 719 (30 days after the first point). */
    return Array.isArray(times) &&
      times.length >= WEATHER_CHART_WINDOW_HOURS + 360;
  }

  function weatherChartUpdateControls() {
    const previous = $("#weather-chart-previous");
    const next = $("#weather-chart-next");
    const label = $("#weather-chart-span-label");
    const allWindowsAvailable = weatherChartSupportsAllWindows();
    if (previous) previous.disabled =
      !allWindowsAvailable || weatherChartState.windowIndex <= 0;
    if (next) next.disabled =
      !allWindowsAvailable || weatherChartState.windowIndex >= 2;
    if (label) {
      const labels = [
        "15 DAYS BEFORE · TODAY",
        "7 PAST · TODAY · 7 AHEAD",
        "TODAY · 15 DAYS AHEAD"
      ];
      label.textContent = translateValue(labels[weatherChartState.windowIndex] || labels[1]);
    }
    const controls = $("#weather-chart-series-controls");
    if (controls) {
      controls.querySelectorAll("[data-weather-series]").forEach(button => {
        const series = WEATHER_CHART_SERIES.find(item =>
          item.key === button.dataset.weatherSeries);
        if (series) button.style.setProperty("--series-color", series.color);
        const active = weatherChartState.visible[button.dataset.weatherSeries] !== false;
        button.classList.toggle("active", active);
        button.setAttribute("aria-pressed", active ? "true" : "false");
      });
    }
  }

  function weatherChartUpdateDateAxis() {
    const axis = $("#weather-chart-date-labels");
    const viewport = $("#weather-trend-viewport");
    if (!axis || !viewport) return;
    axis.replaceChildren();
    const dates = weatherChartState.dailyDates;
    const hourly = weatherChartState.hourly;
    if (!hourly || !Array.isArray(hourly.time) || dates.length === 0) return;

    const startPoint = weatherChartState.windowStarts[weatherChartState.windowIndex] || 0;
    const startDate = typeof hourly.time[startPoint] === "string"
      ? hourly.time[startPoint].slice(0, 10) : "";
    let firstDay = dates.indexOf(startDate);
    if (firstDay < 0) {
      firstDay = weatherChartClamp(
        weatherChartState.todayDailyIndex +
          WEATHER_CHART_START_OFFSETS[weatherChartState.windowIndex],
        0, dates.length - 1);
    }
    const dayCount = Math.min(
      WEATHER_CHART_WINDOW_DAYS, dates.length - firstDay);
    if (dayCount <= 0) return;

    const width = Math.max(1, viewport.clientWidth || weatherChartState.viewportWidth || 900);
    /* A compact MM/DD label fits comfortably in a 60px day cell. */
    let tickCount = Math.min(15, Math.floor(width / 60));
    if (tickCount % 2 === 0) tickCount -= 1;
    tickCount = Math.max(3, tickCount);
    tickCount = Math.min(tickCount, dayCount);
    if (tickCount % 2 === 0) tickCount -= 1;

    const locale = state.language === "id" ? "id-ID" : "en-US";
    for (let tick = 0; tick < tickCount; ++tick) {
      const dayOffset = Math.round(
        (dayCount - 1) * tick / Math.max(1, tickCount - 1));
      const dayIndex = firstDay + dayOffset;
      const date = dates[dayIndex];
      const parsed = new Date(date + "T12:00:00Z");
      const label = document.createElement("span");
      label.textContent = Number.isNaN(parsed.getTime()) ? date :
        new Intl.DateTimeFormat(locale, {
          timeZone:"UTC", month:"2-digit", day:"2-digit"
        }).format(parsed);
      if (date === weatherChartState.todayDate) {
        label.classList.add("today");
        label.setAttribute("aria-label", translateValue("TODAY") + " " + label.textContent);
      }
      label.style.gridColumn = String(dayOffset + 1);
      label.style.textAlign = "center";
      axis.append(label);
    }
    axis.style.gridTemplateColumns = "repeat(" +
      dayCount + ", minmax(0, 1fr))";
  }

  function weatherChartUpdatePosition(animate) {
    const viewport = $("#weather-trend-viewport");
    const svg = $("#weather-trend-svg");
    if (!viewport || !svg) return;
    const startPoint = weatherChartState.windowStarts[weatherChartState.windowIndex] || 0;
    const offset = startPoint * weatherChartState.step;
    svg.style.transition = animate
      ? "transform 320ms cubic-bezier(.22,.61,.36,1)"
      : "none";
    svg.style.transform = "translate3d(" + (-offset).toFixed(2) + "px,0,0)";
    if (!animate) {
      window.requestAnimationFrame(() => svg.style.removeProperty("transition"));
    }
    weatherChartUpdateControls();
    weatherChartUpdateDateAxis();
  }

  function weatherChartSetWindow(index, animate = true) {
    if (!weatherChartSupportsAllWindows() || index < 0 || index > 2 ||
        index === weatherChartState.windowIndex) return;
    weatherChartState.windowIndex = index;
    weatherChartUpdatePosition(animate);
  }

  function weatherChartRender() {
    const viewport = $("#weather-trend-viewport");
    const svg = $("#weather-trend-svg");
    if (!viewport || !svg) return;

    const hourly = weatherChartState.hourly;
    const times = hourly && Array.isArray(hourly.time) ? hourly.time : [];
    const totalPoints = times.length;
    const viewportWidth = Math.max(240, Math.round(viewport.clientWidth || 900));
    const step = viewportWidth / WEATHER_CHART_WINDOW_HOURS;
    const fullWidth = Math.max(viewportWidth, step * Math.max(1, totalPoints));
    weatherChartState.viewportWidth = viewportWidth;
    weatherChartState.step = step;

    svg.replaceChildren();
    svg.setAttribute("viewBox", "0 0 " + fullWidth.toFixed(2) + " " + WEATHER_CHART_HEIGHT);
    svg.style.width = fullWidth.toFixed(2) + "px";
    svg.style.height = WEATHER_CHART_HEIGHT + "px";

    if (totalPoints >= 2) {
      const namespace = "http://www.w3.org/2000/svg";
      const makeSvg = name => document.createElementNS(namespace, name);
      const grid = makeSvg("g");
      grid.setAttribute("class", "weather-trend-grid");

      for (let line = 0; line <= 4; ++line) {
        const y = WEATHER_CHART_PLOT_TOP +
          (WEATHER_CHART_PLOT_BOTTOM - WEATHER_CHART_PLOT_TOP) * line / 4;
        const path = makeSvg("path");
        path.setAttribute("d", "M0 " + y.toFixed(2) + "H" + fullWidth.toFixed(2));
        grid.append(path);
      }
      for (let point = 0; point < totalPoints; point += 24) {
        const x = point * step;
        const line = makeSvg("path");
        line.setAttribute("d", "M" + x.toFixed(2) + " " +
          WEATHER_CHART_PLOT_TOP + "V" + WEATHER_CHART_PLOT_BOTTOM);
        grid.append(line);
      }
      svg.append(grid);

      WEATHER_CHART_SERIES.forEach(series => {
        const values = hourly[series.key];
        const path = makeSvg("path");
        path.setAttribute("class", "weather-trend-line");
        path.setAttribute("data-weather-series-line", series.key);
        path.setAttribute("stroke", series.color);
        path.style.display = weatherChartState.visible[series.key] ? "" : "none";

        let data = "";
        let connected = false;
        if (Array.isArray(values)) {
          const count = Math.min(totalPoints, values.length);
          for (let point = 0; point < count; ++point) {
            const value = values[point];
            if (typeof value !== "number" || !Number.isFinite(value)) {
              connected = false;
              continue;
            }
            const clamped = weatherChartClamp(value, series.min, series.max);
            const normalized = WEATHER_CHART_INSET +
              ((clamped - series.min) / (series.max - series.min)) *
                WEATHER_CHART_SPAN;
            const x = point * step;
            const y = WEATHER_CHART_PLOT_BOTTOM -
              normalized / 1000 *
                (WEATHER_CHART_PLOT_BOTTOM - WEATHER_CHART_PLOT_TOP);
            data += (connected ? " L" : "M") +
              x.toFixed(2) + " " + y.toFixed(2);
            connected = true;
          }
        }
        path.setAttribute("d", data);
        svg.append(path);
      });

      if (weatherChartState.todayHourlyIndex >= 0 &&
          weatherChartState.todayHourlyIndex < totalPoints) {
        const today = makeSvg("path");
        const x = weatherChartState.todayHourlyIndex * step;
        today.setAttribute("class", "weather-trend-today-marker");
        today.setAttribute("d", "M" + x.toFixed(2) + " " +
          WEATHER_CHART_PLOT_TOP + "V" + WEATHER_CHART_PLOT_BOTTOM);
        svg.append(today);
      }
    }

    weatherChartUpdatePosition(false);
    weatherChartUpdateEmpty();
  }

  function renderWeatherTrendChart(hourly, daily, timezone, todayIndex) {
    const times = hourly && Array.isArray(hourly.time) ? hourly.time : [];
    const dates = daily && Array.isArray(daily.time) ? daily.time : [];
    const clock = weatherCurrentLocalHour(timezone);
    const todayDate = dates[todayIndex] || clock.date;
    let resolvedDailyIndex = dates.indexOf(todayDate);
    if (resolvedDailyIndex < 0) resolvedDailyIndex = Number.isInteger(todayIndex) ? todayIndex : -1;

    let todayHourlyIndex = times.findIndex(timestamp =>
      typeof timestamp === "string" && timestamp.slice(0, 10) === todayDate);
    if (todayHourlyIndex < 0 && times.length && dates.length) {
      const firstDay = dates.indexOf(String(times[0]).slice(0, 10));
      if (firstDay >= 0 && resolvedDailyIndex >= 0) {
        todayHourlyIndex = (resolvedDailyIndex - firstDay) * 24;
      }
    }
    if (todayHourlyIndex < 0 && times.length >= WEATHER_CHART_WINDOW_HOURS) {
      todayHourlyIndex = Math.floor((times.length - WEATHER_CHART_WINDOW_HOURS) / 2);
    }

    weatherChartState.hourly = times.length >= 2 ? hourly : null;
    weatherChartState.dailyDates = dates;
    weatherChartState.todayDate = todayDate;
    weatherChartState.todayDailyIndex = resolvedDailyIndex;
    weatherChartState.todayHourlyIndex = todayHourlyIndex;
    const maximumStart = Math.max(0, times.length - WEATHER_CHART_WINDOW_HOURS);
    weatherChartState.windowStarts = WEATHER_CHART_START_OFFSETS.map(offset =>
      weatherChartClamp(
        (todayHourlyIndex >= 0 ? todayHourlyIndex : 0) + offset * 24,
        0, maximumStart));
    weatherChartRender();
  }

  function bindWeatherChartEvents() {
    const controls = $("#weather-chart-series-controls");
    const previous = $("#weather-chart-previous");
    const next = $("#weather-chart-next");
    const viewport = $("#weather-trend-viewport");

    if (controls) {
      controls.addEventListener("click", event => {
        const button = event.target.closest("[data-weather-series]");
        if (!button) return;
        const key = button.dataset.weatherSeries;
        if (!(key in weatherChartState.visible)) return;
        weatherChartState.visible[key] = !weatherChartState.visible[key];
        const line = $("#weather-trend-svg").querySelector(
          '[data-weather-series-line="' + key + '"]');
        if (line) line.style.display = weatherChartState.visible[key] ? "" : "none";
        weatherChartUpdateControls();
        weatherChartUpdateEmpty();
      });
    }
    if (previous) previous.addEventListener("click", () =>
      weatherChartSetWindow(weatherChartState.windowIndex - 1, true));
    if (next) next.addEventListener("click", () =>
      weatherChartSetWindow(weatherChartState.windowIndex + 1, true));

    if (viewport) {
      viewport.addEventListener("pointerdown", event => {
        if (!event.isPrimary || (event.pointerType === "mouse" && event.button !== 0)) return;
        weatherChartState.touchStart = {x:event.clientX, y:event.clientY};
      });
      viewport.addEventListener("pointerup", event => {
        const start = weatherChartState.touchStart;
        weatherChartState.touchStart = null;
        if (!start) return;
        const dx = event.clientX - start.x;
        const dy = event.clientY - start.y;
        if (Math.abs(dx) < 48 || Math.abs(dx) < Math.abs(dy) * 1.2) return;
        weatherChartSetWindow(
          weatherChartState.windowIndex + (dx < 0 ? 1 : -1), true);
      });
      viewport.addEventListener("pointercancel", () => {
        weatherChartState.touchStart = null;
      });
      viewport.addEventListener("keydown", event => {
        if (event.key !== "ArrowLeft" && event.key !== "ArrowRight") return;
        event.preventDefault();
        weatherChartSetWindow(
          weatherChartState.windowIndex + (event.key === "ArrowRight" ? 1 : -1),
          true);
      });
      viewport.tabIndex = 0;
      if (typeof ResizeObserver === "function") {
        weatherChartState.resizeObserver = new ResizeObserver(() => {
          if (weatherChartState.hourly) weatherChartRender();
        });
        weatherChartState.resizeObserver.observe(viewport);
      } else {
        window.addEventListener("resize", () => {
          if (weatherChartState.hourly) weatherChartRender();
        }, {passive:true});
      }
    }
    weatherChartUpdateControls();
  }

  function renderWeather(data) {
    state.weather = data;
    const available = data && data.available === true &&
      data.data && data.data.daily && Array.isArray(data.data.daily.time) &&
      data.data.hourly && Array.isArray(data.data.hourly.time);
    if (!available) {
      updateWeatherNavIcon(null, null);
      const status = data && data.status ? data.status.replace(/_/g, " ").toUpperCase() : "WAITING";
      weatherSetStatus(status, data && data.status === "error" ? "error" : "");
      $("#weather-updated").textContent = data && data.last_error
        ? translateValue("LAST REQUEST FAILED") : translateValue("NOT UPDATED");
      $("#weather-gti").textContent = "--";
      $("#weather-energy").textContent = "--";
      renderWeatherTrendChart(null, null, null, -1);
      renderWeatherHourlyRain(null, null);
      if (data && data.status === "not_configured") {
        $("#weather-today-title").textContent = translateValue("Set a forecast location");
      }
      return;
    }

    const daily = data.data.daily;
    const hourly = data.data.hourly;
    const timezone = data.data.timezone || readWeatherLocation()?.timezone || "UTC";
    const currentHourIndex = weatherCurrentHourIndex(hourly, timezone);
    updateWeatherNavIcon(
      currentHourIndex >= 0 ? hourly.weather_code?.[currentHourIndex] : null,
      currentHourIndex >= 0 ? hourly.time[currentHourIndex] : null
    );
    renderWeatherHourlyRain(hourly, timezone);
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
    let todayIndex = daily.time.indexOf(weatherCurrentLocalHour(timezone).date);
    if (todayIndex < 0) {
      todayIndex = weatherChartClamp(
        count >= 31 ? 15 : Math.floor(count / 2), 0, Math.max(0, count - 1));
    }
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
    renderWeatherTrendChart(hourly, daily, timezone, todayIndex);
    const dailyStart = Math.max(0, Math.min(todayIndex - 7, count - 15));
    const dailyEnd = Math.min(count, dailyStart + 15);
    $("#weather-count").textContent = translateValue((dailyEnd - dailyStart) + " DAYS");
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
    const visibleDates = daily.time.slice(dailyStart, dailyEnd);
    const dailyGrossEnergies = visibleDates.map(date => {
      const gti = weatherDailySolarExposure(hourly, date);
      return gti === null ? null : gti * panelKwp * panelPr;
    });
    const validGrossEnergies = dailyGrossEnergies.filter(value =>
      typeof value === "number" && Number.isFinite(value) && value >= 0);
    const maxGrossEnergy = validGrossEnergies.length ? Math.max(...validGrossEnergies) : 0;
    visibleDates.forEach((date, index) => {
      const dailyIndex = dailyStart + index;
      const type = dailyIndex < todayIndex ? "history" :
        dailyIndex === todayIndex ? "today" : "future";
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
      const ghiMj = daily.shortwave_radiation_sum?.[dailyIndex];
      const dayGhi = typeof ghiMj === "number" && Number.isFinite(ghiMj) ? ghiMj / 3.6 : null;
      const valueItems = [
        ["PANEL GTI", weatherNumber(dayGti, 2) + " kWh/m²"],
        ["HORIZONTAL GHI", weatherNumber(dayGhi, 2) + " kWh/m²"],
        ["GROSS ENERGY", weatherNumber(dayGrossEnergy, 2) + " kWh"],
        ["HIGH / LOW", weatherNumber(daily.temperature_2m_max?.[dailyIndex]) + "° / " +
          weatherNumber(daily.temperature_2m_min?.[dailyIndex]) + "°C"],
        ["RAIN CHANCE", weatherNumber(daily.precipitation_probability_max?.[dailyIndex], 0) + "%"],
        ["RAIN TOTAL", weatherNumber(daily.precipitation_sum?.[dailyIndex]) + " mm"],
        ["WIND", weatherNumber(daily.wind_speed_10m_max?.[dailyIndex]) + " km/h"]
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
      updateWeatherNavIcon(null, null);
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
    if (WEBSITE_STATIC_DEMO_MODE) return;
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

