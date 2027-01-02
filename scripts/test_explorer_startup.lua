-- Run with JS_ReaScriptAPI in a disposable RequiemOpeningTest profile.
-- Start with Media Explorer closed and its directory tree enabled. Run
-- with floating and docked profiles, and with tabs and right sidebar on/off.
local r = reaper
local root = r.GetResourcePath()
assert(root:match("[/\\]RequiemOpeningTest$"), "Use a disposable RequiemOpeningTest profile")
local log = assert(io.open(root.."/test.txt", "w"))
local function wait(seconds)
  local deadline = r.time_precise() + seconds
  repeat coroutine.yield() until r.time_precise() >= deadline
end
local function layout(explorer)
  local parts = {}
  local function check(id, enabled)
    local child = r.JS_Window_FindChildByID(explorer, id)
    assert((child ~= nil) == enabled, ("Unexpected control state for 0x%x"):format(id))
    if not child then return end
    local ok, x, y, right, bottom = r.JS_Window_GetRect(child)
    assert(ok)
    parts[#parts+1] = table.concat({id, x, y, right, bottom}, ",")
    if (id == 1001 or id == 1000) and r.GetOS():match("Win") then
      local font = r.JS_WindowMessage_Send(child, "0x0031", 0, 0, 0, 0) -- WM_GETFONT
      assert(font and font ~= 0, "Missing list or tree font")
      parts[#parts+1] = tostring(font)
    end
  end
  check(1001, true)
  check(1000, true)
  check(0x72d0, true)
  check(0x72c2, r.GetExtState("Requiem", "EnableTabs") == "1")
  check(0x72e0, r.GetExtState("Requiem", "ShowRightSidebar") == "1")
  return table.concat(parts, " ")
end
local function test()
  wait(.6)
  for pass = 1, 3 do
    if pass > 1 then
      r.Main_OnCommand(50124, 0)
      if pass == 2 then wait(.5) end -- also exercise immediate reopen on pass 3
      r.Main_OnCommand(50124, 0)
    end
    local explorer = assert(r.OpenMediaExplorer("", false))
    -- No defer between opening the window and sampling its layout.
    local first = layout(explorer)
    wait(.5)
    local settled = layout(explorer)
    log:write(pass, " open ", first, "\n", pass, " settled ", settled, "\n")
    assert(first == settled, "Media Explorer changed layout after opening")
  end
end
local task = coroutine.create(test)
local function run()
  local ok, err = coroutine.resume(task)
  if ok and coroutine.status(task) ~= "dead" then return r.defer(run) end
  log:write(ok and "PASS" or "FAIL", " ", tostring(err or ""), "\n")
  log:close()
  r.defer(function() r.Main_OnCommand(40004, 0) end)
end
run()
