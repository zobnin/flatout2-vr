#pragma once

namespace quest {
// Appended to OptionsMenu.bed in its own lexical scope. The PC version
// already has a value picker with focus, arrows, key repeat and sounds.
inline constexpr char optionsMenu[] = R"lua(
if PC and menu_options and Input.QuestDisplay and Input.QuestChoices then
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
  local oldOK,oldBack
  function menu_options.init(self)
    oldOK,oldBack = BUTTON_OK,BUTTON_BACK
    BUTTON_OK,BUTTON_BACK = BUTTON_XBOX_A,BUTTON_XBOX_B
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
    BUTTON_OK,BUTTON_BACK = oldOK,oldBack
    deinit(self)
  end
end
)lua";
} // namespace quest
