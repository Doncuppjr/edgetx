-- Head Tracker App for EdgeTX 3. Install in /SCRIPTS/TOOLS.
local snapshot
local frameRate, sampleRate
local previous, previousTime
local yachtCount, yachtAt, yachtBuild
local nextRefresh, nextLog = 0, 0
local filename, logError
local rowKeys = {
  "connected", "mixerPeriodUs", "frameAgeMs", "frames", "checksumErrors",
  "anchorBuild", "intervalUs", "phy", "anchorReceived", "anchorSuperseded",
  "anchorUartErrors", "anchorUartAborts", "anchorInvalid", "yachtBuild",
  "yachtSamples", "yachtSent", "yachtSkipped", "yachtErrors",
}

local function quote(value)
  if value == nil then return "" end
  if type(value) == "string" then return '"' .. string.gsub(value, '"', '""') .. '"' end
  return tostring(value)
end

local function append(path, mode, line)
  local file, err = io.open(path, mode)
  if not file then return nil, err end
  local result, writeError = io.write(file, line)
  io.close(file)
  return result, writeError
end

local function startLog()
  local date = getDateTime()
  local path = string.format("/LOGS/HeadTracker-%04d%02d%02d-%02d%02d%02d-%u.csv",
    date.year, date.mon, date.day, date.hour, date.min, date.sec, getTime())
  local labels = "time_s,model,edgetx,rf_mode,trainer_hz,imu_hz," .. table.concat(rowKeys, ",")
  local ok, err = append(path, "w", labels .. "\n")
  if ok then
    filename, logError, nextLog = path, nil, getTime()
  else
    logError = err or "Cannot open log"
  end
end

local function rfMode()
  if getFieldInfo("RFMD") then
    local mode = getValue("RFMD")
    if type(mode) == "number" then return mode end
  end
end

local function writeLog(now)
  local currentModel = model.getInfo()
  local values = {
    quote(getRtcTime()), quote(currentModel.name), quote(getVersion()),
    quote(rfMode()), quote(frameRate), quote(sampleRate),
  }
  for _, key in ipairs(rowKeys) do
    values[#values + 1] = quote(snapshot[key])
  end
  local ok, err = append(filename, "a", table.concat(values, ",") .. "\n")
  if not ok then
    filename, logError = nil, err or "Write failed"
  end
  nextLog = now + 100
end

local function displayValue(value, suffix)
  if value == nil then return "-" end
  return tostring(value) .. (suffix or "")
end

local function update(now)
  local data = getTrainerDiagnostics()
  if previous and now > previousTime then
    local interval = now - previousTime
    frameRate = data.connected and previous.connected and
      math.floor((data.frames - previous.frames) * 100 / interval + 0.5) or nil
  end
  local count = data.yachtSamples
  if not count or data.yachtBuild ~= yachtBuild then
    sampleRate, yachtCount, yachtAt, yachtBuild = nil, count, now, data.yachtBuild
  elseif count ~= yachtCount and now > yachtAt then
    local rate = math.floor(((count - yachtCount) % 16777216) * 100 / (now - yachtAt) + 0.5)
    sampleRate = rate <= 1000 and rate or nil
    yachtCount, yachtAt = count, now
  end
  previous, previousTime, snapshot = data, now, data
  nextRefresh = now + 100
end

local function draw()
  local d = snapshot
  local modelName = model.getInfo().name or "-"
  local appVersion = getVersion()
  local function value(label, item, x, y)
    lcd.drawText(x, y, label .. "  " .. item, 0)
  end

  lcd.clear()
  lcd.drawText(12, 8, "Head Tracker", DBLSIZE)
  value("Model", modelName, 12, 44)
  value("EdgeTX", appVersion, 245, 44)
  value("Trainer", d.connected and "Connected" or "Waiting", 12, 69)
  value("Frame rate", displayValue(frameRate, " Hz"), 245, 69)
  value("BLE", displayValue(d.intervalUs, " us"), 12, 93)
  value("PHY", d.phy == 2 and "LE 2M" or d.phy == 1 and "LE 1M" or "-", 245, 93)
  value("Mixer", displayValue(d.mixerPeriodUs, " us"), 12, 117)
  value("RF mode", displayValue(rfMode()), 245, 117)
  value("YACHT", displayValue(d.yachtBuild), 12, 151)
  value("ANCHOR", displayValue(d.anchorBuild), 245, 151)
  value("IMU rate", displayValue(sampleRate, " Hz"), 12, 175)
  value("Superseded", displayValue(d.anchorSuperseded), 245, 175)
  value("YACHT skips", displayValue(d.yachtSkipped), 12, 199)
  value("UART errors", displayValue(d.anchorUartErrors), 245, 199)
  value("IMU errors", displayValue(d.yachtErrors), 12, 223)
  value("UART aborts", displayValue(d.anchorUartAborts), 245, 223)
  value("Last frame", displayValue(d.frameAgeMs, " ms"), 12, 247)
  value("Checksum errors", displayValue(d.checksumErrors), 245, 247)
  lcd.drawText(12, 277, filename and "ENTER: Stop Log" or "ENTER: Start Log", INVERS)
  lcd.drawText(12, 298, logError or (filename and string.sub(filename, 7) or "CSV logging off"), SMLSIZE)
end

local function run(event)
  if event == EVT_VIRTUAL_EXIT then return 1 end
  if type(getTrainerDiagnostics) ~= "function" then
    lcd.clear()
    lcd.drawText(12, 20, "Head Tracker", DBLSIZE)
    lcd.drawText(12, 70, "Trainer diagnostics require the matching EdgeTX build.", 0)
    return 0
  end

  local now = getTime()
  if now >= nextRefresh then update(now) end
  if event == EVT_VIRTUAL_ENTER then
    if filename then filename = nil else startLog() end
  end
  if filename and now >= nextLog then writeLog(now) end
  draw()
  return 0
end

return { run = run }
