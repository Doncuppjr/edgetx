-- TX15 internal GPS diagnostics for EdgeTX 3. Install in /SCRIPTS/TOOLS.
local filename, logError
local nextLog = 0

local function number(value, divisor)
  if type(value) == "number" and value == value then
    return value / (divisor or 1)
  end
end

local function display(value, fmt)
  if value == nil then return "-" end
  return string.format(fmt, value)
end

local function readGps()
  if type(getTxGPS) ~= "function" then return nil end
  local raw = getTxGPS()
  if type(raw) ~= "table" then return nil end
  local data = {
    fix = raw.fix == true,
    sats = number(raw.numsat),
  }
  if data.fix then
    data.lat = number(raw.lat)
    data.lon = number(raw.lon)
    data.alt = number(raw.alt, 10)
    data.speed = number(raw.speed, 10)
    data.course = number(raw.heading, 10)
    if type(raw.hdop) == "number" and raw.hdop > 0 then
      data.hdop = number(raw.hdop, 100)
    end
  end
  return data
end

local function append(path, mode, line)
  local file, err = io.open(path, mode)
  if not file then return nil, err end
  local result, writeError = io.write(file, line)
  io.close(file)
  return result, writeError
end

local function startLog(now)
  local d = getDateTime()
  local path = string.format("/LOGS/TX15-GPS-%04d%02d%02d-%02d%02d%02d-%u.csv",
    d.year, d.mon, d.day, d.hour, d.min, d.sec, now)
  local header = "time_s,api_available,fix_reported,satellites_used,latitude_deg,longitude_deg,altitude_m,speed_m_s,course_deg,hdop\n"
  local ok, err = append(path, "w", header)
  if ok then
    filename, logError, nextLog = path, nil, now
  else
    logError = err or "Cannot open log"
  end
end

local function csv(value, fmt)
  if value == nil then return "" end
  return string.format(fmt, value)
end

local function writeLog(now, data)
  local d = data or {}
  local fields = {
    tostring(getRtcTime()), data and "1" or "0", data and (d.fix and "1" or "0") or "",
    csv(d.sats, "%d"), csv(d.lat, "%.6f"), csv(d.lon, "%.6f"),
    csv(d.alt, "%.1f"), csv(d.speed, "%.1f"), csv(d.course, "%.1f"), csv(d.hdop, "%.2f"),
  }
  local ok, err = append(filename, "a", table.concat(fields, ",") .. "\n")
  if ok then
    nextLog = now + 100
  else
    filename, logError = nil, err or "Write failed"
  end
end

local page, firstRow = 1, 1
local rowsPerPage = 8
local pageNames = {"Overview", "Satellites", "Sky plot", "Settings"}
local systems = {
  [0] = {"GPS", "G"}, [1] = {"SBAS", "S"}, [2] = {"Galileo", "E"},
  [3] = {"BeiDou", "C"}, [4] = {"IMES", "I"}, [5] = {"QZSS", "J"},
  [6] = {"GLONASS", "R"}, [7] = {"NavIC", "N"},
}
local qualityNames = {
  [0] = "No signal", "Searching", "Acquired", "Unusable",
  "Code lock", "Code/carrier", "Code/carrier", "Code/carrier",
}
local snapshot, sequence, nextRead
local satellites, skyPoints = {}, nil

local function readSatellites(now)
  if nextRead and now < nextRead and nextRead - now <= 50 then return end
  nextRead = now + 50
  snapshot = type(getTxGPSSatellites) == "function" and getTxGPSSatellites(sequence) or nil
  if not snapshot or not snapshot.fresh then
    sequence, satellites, skyPoints = nil, {}, nil
  elseif snapshot.satellites then
    sequence, satellites, skyPoints = snapshot.sequence, snapshot.satellites, nil
    table.sort(satellites, function(a, b)
      if a.used ~= b.used then return a.used end
      if a.cn0 ~= b.cn0 then return a.cn0 > b.cn0 end
      if a.gnssId ~= b.gnssId then return a.gnssId < b.gnssId end
      return a.svId < b.svId
    end)
  end
  firstRow = math.min(firstRow, math.max(1, #satellites - rowsPerPage + 1))
end

local function satStatus()
  if type(getTxGPSSatellites) ~= "function" then return "Firmware has no NAV-SAT Lua API" end
  if not snapshot then return "Waiting for UBX NAV-SAT" end
  if not snapshot.fresh then return string.format("NAV-SAT stale  (%.1fs old)", snapshot.ageMs / 1000) end
  local limited = snapshot.truncated and string.format("  |  %d retained", snapshot.count) or ""
  return string.format("%d reported  |  %d used  |  %.1fs old%s",
    snapshot.reported, snapshot.used, snapshot.ageMs / 1000, limited)
end

local function drawOverview(data)
  local d = data or {}
  local status = "Internal GPS unavailable"
  if data then status = d.fix and "Fix reported" or "No fix reported" end
  local function field(label, value, x, y)
    lcd.drawText(x, y, label .. "  " .. value, 0)
  end
  lcd.drawText(12, 52, status, INVERS)
  field("Satellites used", display(d.sats, "%d"), 12, 89)
  field("HDOP", display(d.hdop, "%.2f"), 250, 89)
  field("Latitude", display(d.lat, "%.6f"), 12, 121)
  field("Longitude", display(d.lon, "%.6f"), 250, 121)
  field("Altitude", display(d.alt, "%.1f m"), 12, 153)
  field("Speed", display(d.speed, "%.1f m/s"), 250, 153)
  field("Ground course", display(d.course, "%.1f deg"), 12, 185)
  lcd.drawText(12, 221, satStatus(), SMLSIZE)
  if snapshot and snapshot.fresh and snapshot.maxCn0 > 0 then
    field("Strongest signal", snapshot.maxCn0 .. " dB-Hz", 12, 242)
  end
end

local function drawList()
  lcd.drawText(12, 50, satStatus(), SMLSIZE)
  if not snapshot or not snapshot.fresh then return end
  if #satellites == 0 then
    lcd.drawText(12, 90, "Receiver reports zero satellites", 0)
    return
  end

  local columns = {12, 129, 214, 267, 319, 374}
  local headings = {"System / SV", "dB-Hz", "Used", "Elev", "Azim", "Tracking"}
  for i, title in ipairs(headings) do
    lcd.drawText(columns[i], 72, title, INVERS)
  end
  local lastRow = math.min(#satellites, firstRow + rowsPerPage - 1)
  for i = firstRow, lastRow do
    local sat = satellites[i]
    local system = systems[sat.gnssId]
    local name = system and system[1] or "GNSS " .. sat.gnssId
    local y = 94 + (i - firstRow) * 20
    lcd.drawText(columns[1], y, name .. " " .. sat.svId, SMLSIZE)
    lcd.drawText(columns[2], y, sat.cn0 > 0 and tostring(sat.cn0) or "-", SMLSIZE)
    lcd.drawText(columns[3], y, sat.used and "Yes" or "No", sat.used and SMLSIZE + INVERS or SMLSIZE)
    lcd.drawText(columns[4], y, display(sat.elevation, "%d"), SMLSIZE)
    lcd.drawText(columns[5], y, display(sat.azimuth, "%d"), SMLSIZE)
    local tracking = sat.health == 2 and "Unhealthy" or (qualityNames[sat.quality] or "-")
    lcd.drawText(columns[6], y, tracking, SMLSIZE)
  end
  lcd.drawText(12, 254, string.format("Rows %d-%d of %d   |   Turn dial to scroll", firstRow, lastRow, #satellites), SMLSIZE)
end

local skyX, skyY, horizon = 135, 164, 78

local function projectSky()
  local positions, labels = {}, {}
  for _, sat in ipairs(satellites) do
    if sat.elevation and sat.azimuth and sat.elevation >= 0 then
      local a = math.rad(sat.azimuth)
      local r = (90 - sat.elevation) * horizon / 90
      local x = math.floor(skyX + r * math.sin(a) + 0.5)
      local y = math.floor(skyY - r * math.cos(a) + 0.5)
      local size = 2 + math.min(5, math.floor(sat.cn0 / 9))
      positions[#positions + 1] = {x, y, size, sat}
    end
  end
  for _, p in ipairs(positions) do
    local sat = p[4]
    if sat.used or sat.cn0 > 0 then
      local x, y = p[1] + p[3] + 2, math.max(84, math.min(232, p[2] - 8))
      if x > 207 then x = p[1] - p[3] - 30 end
      local free = true
      for _, label in ipairs(labels) do
        if math.abs(x - label[1]) < 30 and math.abs(y - label[2]) < 15 then
          free = false
          break
        end
      end
      if free then
        local system = systems[sat.gnssId]
        p[5], p[6], p[7] = x, y, (system and system[2] or "?") .. sat.svId
        labels[#labels + 1] = {x, y}
      end
    end
  end
  return positions
end

local function drawSky()
  lcd.drawText(12, 50, satStatus(), SMLSIZE)
  lcd.drawCircle(skyX, skyY, horizon, 0)
  lcd.drawCircle(skyX, skyY, 52, 0)
  lcd.drawCircle(skyX, skyY, 26, 0)
  lcd.drawText(skyX - 5, 70, "N", SMLSIZE)
  lcd.drawText(40, skyY - 7, "W", SMLSIZE)
  lcd.drawText(222, skyY - 7, "E", SMLSIZE)
  lcd.drawText(skyX - 4, 244, "S", SMLSIZE)
  lcd.drawText(252, 77, "Elevation rings", 0)
  lcd.drawText(252, 99, "0 / 30 / 60 deg, 90 at center", SMLSIZE)
  lcd.drawFilledCircle(257, 128, 4, 0)
  lcd.drawText(270, 119, "Used in solution", SMLSIZE)
  lcd.drawCircle(257, 151, 4, 0)
  lcd.drawText(270, 142, "Reported, unused", SMLSIZE)
  lcd.drawText(252, 166, "Larger dot = stronger signal", SMLSIZE)
  if not snapshot or not snapshot.fresh then return end

  if not skyPoints then skyPoints = projectSky() end
  local positions = skyPoints

  -- Stronger and used markers stay visible when positions overlap.
  for i = #positions, 1, -1 do
    local p = positions[i]
    if p[4].used then lcd.drawFilledCircle(p[1], p[2], p[3], 0)
    else lcd.drawCircle(p[1], p[2], p[3], 0) end
  end
  for _, p in ipairs(positions) do
    if p[7] then lcd.drawText(p[5], p[6], p[7], SMLSIZE) end
  end
  lcd.drawText(252, 200, string.format("%d plotted  |  %d unplotted",
    #positions, #satellites - #positions), SMLSIZE)
  lcd.drawText(252, 222, "List shows exact dB-Hz and SV IDs", SMLSIZE)
end

local onOff = {0, 1}
local settingsRows = {
  {"gps", "GPS", onOff}, {"galileo", "Galileo", onOff},
  {"beidou", "BeiDou", onOff}, {"glonass", "GLONASS", onOff},
  {"qzss", "QZSS", onOff}, {"sbas", "SBAS", onOff},
  {"rate", "Navigation rate", {1, 2, 5, 10}},
  {"baud", "GPS UART baud", {115200, 230400}},
}

local settingsRow, settingsChoice = 1, 1
local settingsData, settingsNotice, nextSettingsRead
local editing = false

local function readSettings(now)
  if nextSettingsRead and now < nextSettingsRead and nextSettingsRead - now <= 25 then return end
  nextSettingsRead = now + 25
  settingsData = type(getTxGPSConfig) == "function" and getTxGPSConfig() or nil
end

local function appliedSetting(key)
  if not settingsData or not settingsData.fresh then return nil end
  if key == "baud" or key == "rate" then return settingsData[key] end
  if not settingsData.constellations then return nil end
  local enabled = settingsData.constellations[key]
  if enabled == nil then return nil end
  return enabled and 1 or 0
end

local function settingText(key, value)
  if value == nil then return "-" end
  if key == "rate" then return string.format("%g Hz", value) end
  if key == "baud" then return string.format("%d", value) end
  return value == 1 and "On" or "Off"
end

local function handleSettings(event)
  local row = settingsRows[settingsRow]
  local advance = event == EVT_VIRTUAL_NEXT or
                  (EVT_VIRTUAL_NEXT_REPT and event == EVT_VIRTUAL_NEXT_REPT)
  local reverse = event == EVT_VIRTUAL_PREV or
                  (EVT_VIRTUAL_PREV_REPT and event == EVT_VIRTUAL_PREV_REPT)
  if advance or reverse then
    local step = advance and 1 or -1
    if editing then
      settingsChoice = (settingsChoice - 1 + step) % #row[3] + 1
    else
      settingsRow = (settingsRow - 1 + step) % #settingsRows + 1
    end
  elseif event == EVT_VIRTUAL_ENTER and settingsData and settingsData.connected and
         not settingsData.pending and type(setTxGPSConfig) == "function" then
    if editing then
      if setTxGPSConfig(row[1], row[3][settingsChoice]) then
        settingsNotice = nil
        nextSettingsRead = nil
      else
        settingsNotice = "Request rejected by EdgeTX"
      end
      editing = false
    elseif settingsData.fresh then
      settingsChoice, settingsNotice = 1, nil
      local current = appliedSetting(row[1])
      for i, value in ipairs(row[3]) do
        if value == current then settingsChoice = i end
      end
      editing = true
    end
  end
end

local function drawSettings()
  local d = settingsData
  if not d then
    lcd.drawText(12, 57, "Firmware has no GPS settings API", 0)
    return
  end
  local state = settingsNotice or (not d.connected and "Waiting for UBX GPS") or d.status
  lcd.drawText(12, 54, state or "", SMLSIZE)
  lcd.drawText(12, 76, "Setting", INVERS)
  lcd.drawText(214, 76, "Receiver", INVERS)
  lcd.drawText(339, 76, "Request", INVERS)
  for i, row in ipairs(settingsRows) do
    local key = row[1]
    local y = 98 + (i - 1) * 18
    local selected = i == settingsRow
    local request = d.requested == key and d.requestedValue or nil
    if editing and selected then request = row[3][settingsChoice] end
    lcd.drawText(12, y, row[2], selected and SMLSIZE + INVERS or SMLSIZE)
    lcd.drawText(214, y, settingText(key, appliedSetting(key)), SMLSIZE)
    lcd.drawText(339, y, settingText(key, request), editing and selected and SMLSIZE + INVERS or SMLSIZE)
  end
  local observed = d.observedIntervalMs and d.observedIntervalMs > 0 and
                   string.format("%.1f Hz", 1000 / d.observedIntervalMs) or "-"
  lcd.drawText(12, 246, "Measured  " .. observed .. "    Radio UART  " .. (d.hostBaud or "-"), SMLSIZE)
  local profile = d.profileStatus or "Receiver RAM"
  local baud = d.savedBaud and ("   Saved baud " .. d.savedBaud) or ""
  lcd.drawText(12, 263, profile .. baud, SMLSIZE)
end

local function run(event)
  if event == EVT_VIRTUAL_EXIT then
    if page == 4 and editing then
      editing = false
      return 0
    end
    return 1
  end
  local now = getTime()
  readSatellites(now)
  if event == EVT_VIRTUAL_NEXT_PAGE then
    page = page % #pageNames + 1
    editing, nextSettingsRead = false, nil
  elseif event == EVT_VIRTUAL_PREV_PAGE then
    page = (page - 2) % #pageNames + 1
    editing, nextSettingsRead = false, nil
  elseif page == 4 then
    readSettings(now)
    handleSettings(event)
  elseif page == 2 and (event == EVT_VIRTUAL_NEXT or event == EVT_VIRTUAL_NEXT_REPT) then
    firstRow = math.min(firstRow + 1, math.max(1, #satellites - rowsPerPage + 1))
  elseif page == 2 and (event == EVT_VIRTUAL_PREV or event == EVT_VIRTUAL_PREV_REPT) then
    firstRow = math.max(1, firstRow - 1)
  elseif event == EVT_VIRTUAL_ENTER then
    if filename then filename = nil else startLog(now) end
  end

  if page == 4 then readSettings(now) end
  local gps
  if page == 1 or (filename and now >= nextLog) then gps = readGps() end
  if filename and now >= nextLog then writeLog(now, gps) end

  lcd.clear()
  lcd.drawText(12, 8, "TX15 GPS", DBLSIZE)
  lcd.drawText(258, 20, pageNames[page] .. "  " .. page .. "/" .. #pageNames, INVERS)
  if page == 1 then drawOverview(gps)
  elseif page == 2 then drawList()
  elseif page == 3 then drawSky()
  else drawSettings() end
  lcd.drawText(12, 283, "PAGE  Change view", INVERS)
  if page == 4 then
    lcd.drawText(214, 283, editing and "Dial  Change   ENTER  Apply" or "Dial  Select   ENTER  Edit", INVERS)
    if editing then lcd.drawText(12, 305, "EXIT  Cancel", SMLSIZE) end
  else
    lcd.drawText(258, 283, filename and "ENTER  Stop CSV" or "ENTER  Start CSV", INVERS)
    lcd.drawText(12, 305, logError or (filename and string.sub(filename, 7) or "CSV logging off"), SMLSIZE)
  end
  return 0
end

return { run = run }
