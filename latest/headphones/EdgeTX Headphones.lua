-- EdgeTX Headphones. Install in /SCRIPTS/TOOLS.
local width, height = LCD_W or 480, LCD_H or 320
local color = type(lcd.RGB) == "function" and type(lcd.sizeText) == "function"
local getState, command = getHeadphones, setHeadphones
local focus, actions = 1, {}
local notice, noticeAt
local palette
if color then
  palette = {
    base = lcd.RGB(0x101820), panel = lcd.RGB(0x1B2733),
    selected = lcd.RGB(0x25463D), bright = lcd.RGB(0xF0F6FA),
    muted = lcd.RGB(0xADC1CD), mint = lcd.RGB(0x85E5C1),
    amber = lcd.RGB(0xFFC683), rail = lcd.RGB(0x334858),
  }
end

local function write(x, y, w, h, label, font, ink, center)
  if not color then
    lcd.drawText(x, y, label:sub(1, math.floor(w / 6)), font or 0)
    return
  end
  local tw, th = lcd.sizeText(label, font)
  if tw > w then
    while #label > 0 and lcd.sizeText(label .. "...", font) > w do label = label:sub(1, -2) end
    label = label .. "..."
    tw, th = lcd.sizeText(label, font)
  end
  lcd.drawText(x + (center and math.max(0, math.floor((w - tw) / 2)) or 0),
    y + math.max(0, math.floor((h - th) / 2)), label, font + ink)
end

local function button(x, y, w, h, label, op, value, enabled)
  local selected = false
  if enabled then
    actions[#actions + 1] = {x = x, y = y, w = w, h = h, op = op, value = value}
    selected = focus == #actions
  end
  if color then
    lcd.drawFilledRectangle(x, y, w, h, selected and palette.selected or palette.panel)
    write(x + 3, y, w - 6, h, label, SMLSIZE or 0,
      selected and palette.mint or enabled and palette.bright or palette.muted, true)
  else
    write(x, y, w, h, label, selected and INVERS or 0)
  end
end

local function routeText(state)
  if state.ready then return "Remote audio ready" end
  if state.connected then return "Waiting for receiver" end
  if state.connecting then return "Connecting..." end
  if state.found then return "Speaker found" end
  if state.scanning then return "Scanning..." end
  return "No speaker connected"
end

local function render(state)
  actions = {}
  lcd.clear()
  local speaker = state.speakerOff and "Off" or "On"
  local volume = state.volume or 100
  local found = state.found or state.connected
  local together = state.connecting or state.connected
  local action = together and "Disconnect" or "Connect"
  local op = together and "disconnect" or "connect"
  local active = state.available == true
  local minus, plus = math.max(0, volume - 5), math.min(100, volume + 5)

  if color then
    local p = palette
    local x = math.max(8, math.floor(width / 28))
    local w = width - x * 2
    local unit = math.floor(height / 8)
    local gap = math.max(4, math.floor(unit / 6))
    local column = math.floor((w - gap) / 2)
    local small = SMLSIZE or 0
    lcd.drawFilledRectangle(0, 0, width, height, p.base)
    write(x, 0, w, unit, "Headphones", MIDSIZE or 0, p.bright)
    lcd.drawFilledRectangle(x, unit, w, 2 * unit - gap, p.panel)
    local label = found and "Anchor Cue Sink" or routeText(state)
    if not active then label = "Anchor audio unavailable" end
    write(x + gap, unit, w - 2 * gap, unit, label, MIDSIZE or 0, active and p.bright or p.amber)
    local detail = not active and "Requires compatible Anchor on UART4" or
      (found and (routeText(state) .. (state.address and "  /  " .. state.address or "")) or
        "Scan for the nice!nano speaker")
    write(x + gap, 2 * unit - gap, w - 2 * gap, unit, detail, small, p.muted)
    button(x, 3 * unit, column, unit - gap, "Scan", "scan", nil, active and not together and not state.scanning)
    button(x + column + gap, 3 * unit, w - column - gap, unit - gap, action, op, nil, active and (together or state.found))
    write(x, 4 * unit - gap, w, unit, "Remote volume   " .. volume .. "%", small, p.bright)
    local step = math.max(40, math.floor(w / 6))
    button(x, 5 * unit - gap, step, unit - gap, "- 5", "volume", minus, active and volume > 0)
    button(x + w - step, 5 * unit - gap, step, unit - gap, "+ 5", "volume", plus, active and volume < 100)
    local rail = w - (step + gap) * 2
    local railX, railY = x + step + gap, 5 * unit + math.floor(unit / 3) - gap
    lcd.drawFilledRectangle(railX, railY, rail, 4, p.rail)
    if volume > 0 then lcd.drawFilledRectangle(railX, railY, math.floor(rail * volume / 100), 4, p.mint) end
    button(x, 6 * unit - gap, column, unit - gap, "Play test cue", "test", nil, active and state.ready)
    write(x + column + gap, 6 * unit - gap, w - column - gap, unit - gap,
      "Internal speaker: " .. speaker, small, state.speakerOff and p.mint or p.bright)
    local status = notice or (state.speakerOff and not state.ready and "Waiting for speaker fallback" or "")
    write(x, 7 * unit - gap, w, unit, status, small, p.muted)
  else
    write(1, 0, width - 2, 8, "Headphones", 0)
    write(1, 9, width - 2, 8, active and routeText(state) or "Anchor unavailable", 0)
    write(1, 18, width - 2, 8, "Speaker " .. speaker .. " Vol " .. volume .. "%", 0)
    button(1, 28, 38, 8, "Scan", "scan", nil, active and not together and not state.scanning)
    button(42, 28, width - 42, 8, action, op, nil, active and (together or state.found))
    button(1, 39, 23, 8, "-5", "volume", minus, active and volume > 0)
    button(26, 39, 23, 8, "+5", "volume", plus, active and volume < 100)
    button(53, 39, width - 53, 8, "Test cue", "test", nil, active and state.ready)
    if notice then write(1, 50, width - 2, 8, notice, 0) end
  end
end

local function activate(action)
  if action and command then
    if command(action.op, action.value) then notice = nil
    else notice, noticeAt = "Request unavailable. Try again.", getTime() end
  end
end

local function run(event, touch)
  if event == EVT_VIRTUAL_EXIT then return 1 end
  if noticeAt and getTime() - noticeAt >= 160 then notice, noticeAt = nil, nil end
  local state = getState and getState() or {}
  if event == EVT_VIRTUAL_NEXT then focus = #actions > 0 and focus % #actions + 1 or 1
  elseif event == EVT_VIRTUAL_PREV then focus = #actions > 0 and (focus - 2) % #actions + 1 or 1
  elseif event == EVT_VIRTUAL_ENTER then activate(actions[focus])
  elseif EVT_TOUCH_TAP and event == EVT_TOUCH_TAP and touch and touch.x and touch.y then
    for index, action in ipairs(actions) do
      if touch.x >= action.x and touch.x < action.x + action.w and
        touch.y >= action.y and touch.y < action.y + action.h then
        focus = index
        activate(action)
        break
      end
    end
  end
  render(state)
  if focus > #actions then focus = 1 end
  return 0
end

return {run = run}
