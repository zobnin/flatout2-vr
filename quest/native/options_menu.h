#pragma once

namespace quest {
// StartScreen.bed uses plain StaticText, which clips child sprites.
// Blink the caption and the menu's confirm sprite on the same timer.
inline constexpr char startScreen[] = R"lua(
if PC and menu_startscreen then
  local init = menu_startscreen.init
  function menu_startscreen.init(self)
    init(self)
    local text = W("start_text")
    local icon = wm.GetResource("enter_btn")
    local size = GetResourceSize(icon)
    local label = TRANSLATOR(UI_CONTINUE)
    local width,height = wm.GetTextExtents(label,fontlarge())
    text:SetTitle(label)
    text:SetPosition(320+(size[1]+4)/2,390)
    local pos = POS(320-(width+size[1]+4)/2,390+(height-size[2])/2)
    local button = Frame{Name="start_confirm",Position=pos,Size=size,Layer=4,IgnoreGlobalAlpha=TRUE}
    button:AttachResource(icon)
    Event:RemoveTimer(self.buttontimerhandle)
    local function blink()
      if text.hide then
        text:ShowWindow()
        button:ShowWindow()
      else
        text:HideWindow()
        button:HideWindow()
      end
      text.hide = not text.hide
    end
    self.buttontimerhandle = Event:AddTimer(blink,300)
  end
  local hide = menu_startscreen.starthide
  function menu_startscreen.starthide(self)
    hide(self)
    local button = W("start_confirm")
    AnimateWindowAlpha(button,button:GetAlpha(),0.0,0.3)
  end
end
)lua";

// Appended to OptionsMenu.bed in its own lexical scope. The PC version
// already has a value picker with focus, arrows, key repeat and sounds.
inline constexpr char optionsMenu[] = R"lua(
if PC and menu_options and Input.QuestDisplay and Input.QuestChoices then
  -- The layouts with and without manual gears list Nitro on different rows.
  for _,item in ipairs(key_config) do
    if item.data[1] == Input.CONTROLLER_BUTTON_B then
      item.title = TRANSLATOR(CONFIG_RAGDOLL)
    end
  end

  local rows = {}
  local titles = {"Resolution", "Refresh rate", "FPS Counter", "Race HUD", "Cockpit Glass"}
  -- Replace the spacer after View Distance. The ten-row preview expands
  -- to show Cockpit Glass and Reset when Game Options opens.
  table.remove(options_game_pc, 7)
  for i,title in ipairs(titles) do
    local item = {title=ConvertToWString(title), type=TYPE_VALUE,
                  category="", setting="", data={}, row=i}
    rows[i] = item
    table.insert(options_game_pc, 6+i, item)
  end

  local function selectTouch()
    if Input.GetNumControllers() > 1 then
      Settings.Control.Controller = 1
      Settings.Control.ControllerGuid = Input.GetControllerGuid(1)
    end
  end

  local create = menu_options.create
  function menu_options.create(self)
    selectTouch()
    create(self)
    -- The last control row is the device selector in both PC layouts.
    -- Keep the controller fixed while the native remapper edits its actions.
    if Input.GetNumControllers() > 1 then
      local device = options_controller[table.getn(options_controller)]
      device.category = ""
      device.setting = ""
      device.action = nil
      device.data = {ConvertToWString("Quest Touch")}
    end
  end

  local reset = reset_defaults
  reset_defaults = function()
    Input.QuestDisplay(0)
    reset()
    selectTouch()
  end

  local init = menu_options.init
  local deinit = menu_options.deinit
  -- During assignment B is a candidate binding. Only Menu cancels.
  local remap = start_remap
  start_remap = function(window,controller,button)
    local wasPending = remapWindow ~= nil
    remap(window,controller,button)
    if remapWindow and not wasPending then
      GUI:SetHelpButtons(BUTTON_BACK,TRANSLATOR(UI_CANCEL))
    elseif wasPending and not remapWindow then
      GUI:SetHelpButtons(BUTTON_OK,TRANSLATOR(UI_SELECT),BUTTON_BACK,TRANSLATOR(UI_BACK))
    end
  end

  function menu_options.init(self)
    for i,item in ipairs(rows) do
      local choices = {Input.QuestChoices(i)}
      item.data = {}
      for j,label in ipairs(choices) do
        item.data[j] = ConvertToWString(label)
      end
    end
    init(self)
    for i,item in ipairs(rows) do
      local value = item.frame.value
      value.getValue = function(v) return Input.QuestDisplay(v.item.row) end
      value.setValue = function(v,index) Input.QuestDisplay(v.item.row,index) end
      value:setTitle()
    end
    local input = W("inputhandler")
    local onKey = input.onKeyPressed
    input.onKeyPressed = function(w,ch,key,scan)
      local leaving = w.category == 1 and key == KeyCodes.BUTTON_SELECT
      onKey(w,ch,key,scan)
      if leaving then Input.QuestDisplay() end
    end
  end

  function menu_options.deinit(self)
    Input.QuestDisplay()
    deinit(self)
  end
end
)lua";
} // namespace quest
