-- Run at startup with a fresh RequiemTabPreviewTest profile, JS_ReaScriptAPI,
-- a dummy audio device and [Requiem] EnableTabs=1, SkipSilence=0.
local r = reaper
local root = r.GetResourcePath()
assert(root:match("[/\\]RequiemTabPreviewTest$"), "Use a disposable test profile")
local log = assert(io.open(root.."/preview-test.txt", "w"))
local function note(...)
  log:write(table.concat({...}, " | "), "\n")
  log:flush()
end
local function wait(seconds)
  local untilTime = r.time_precise() + seconds
  repeat coroutine.yield() until r.time_precise() >= untilTime
end
local function seed()
  local data = root.."/Requiem/Data"
  local folder = root.."/Samples"
  r.RecursiveCreateDirectory(data, 0)
  r.RecursiveCreateDirectory(folder, 0)
  for i, name in ipairs({"Air", "Rain"}) do
    local f = assert(io.open(folder.."/"..name..".wav", "wb"))
    local n = 32000 * (30+i)
    f:write(string.pack("<c4I4c4c4I4I2I2I4I4I2I2c4I4", "RIFF", n+36, "WAVE",
      "fmt ", 16, 1, 1, 16000, 32000, 2, 16, "data", n), string.rep("\0", n))
    f:close()
  end
  local path = folder:gsub("/",package.config:sub(1,1)):gsub("\\","\\\\"):gsub('"','\\"')
  local f = assert(io.open(data.."/MediaExplorerTabs.json", "w"))
  f:write(([=[
{"version":1,"current":0,"tabs":[
  {"page":0,"location":"%s","address":"%s","selection":[[0,"Air.wav"]]},
  {"page":0,"location":"%s","address":"%s","search":{"text":"Rain","words":"Rain"},"selection":[[0,"Rain.wav"]]}
]}]=]):format(path,path,path,path))
  f:close()
end
local function test()
  note(r.GetAppVersion())
  seed()
  local explorer = assert(r.OpenMediaExplorer("", false))
  local function child(id) return assert(r.JS_Window_FindChildByID(explorer,id), id) end
  local function command(id)
    r.JS_WindowMessage_Send(explorer, "WM_COMMAND", id, 0, 0, 0)
  end
  local function arrow(direction)
    local bar = child(0x72c2)
    local _, _, h = r.JS_Window_GetClientSize(bar)
    local x, y = math.floor((direction > 0 and 1.5 or .5)*h), h//2
    r.JS_WindowMessage_Send(bar,"WM_LBUTTONDOWN",1,0,x,y)
    r.JS_WindowMessage_Send(bar,"WM_LBUTTONUP",0,0,x,y)
  end
  local function mode(id) return r.GetToggleCommandStateEx(32063,id) end
  local function preview()
    local _, path, flags, a, b = r.MediaExplorerGetLastPlayedFileInfo()
    return table.concat({path or "",flags,a,b,mode(1011),mode(40015),mode(40070)},"|"),
           r.JS_Window_GetTitle(child(1016))
  end
  local function selected()
    local list = child(1001)
    local _, rows = r.JS_ListView_ListAllSelItems(list)
    return tonumber(rows) and r.JS_ListView_GetItemText(list,tonumber(rows),0) or "-"
  end
  local function check(label, action, target, playing)
    local before, clock = preview()
    local deadline = r.time_precise()+1.1
    action()
    local current = clock
    repeat
      local source, nextClock = preview()
      assert(source==before, label.." changed source, selection or mode")
      if playing then
        assert(nextClock >= current, label.." restarted playback")
      else
        assert(clock==nextClock, label.." moved the preview cursor")
      end
      current = nextClock
      coroutine.yield()
    until r.time_precise() >= deadline
    note(label,selected(),before,clock,current)
    assert(not playing or clock~=current, label.." stopped playback")
    assert(selected()==target, label.." failed to restore file selection")
  end
  wait(1.6)
  note("cold start",selected(),preview())
  assert(selected()=="Air.wav" and preview():sub(1,1)=="|", "Cold open loaded a preview or lost selection")
  if mode(1011)~=1 then command(40035) end
  wait(.3)
  assert(mode(1011)==1)
  local function nextTab() arrow(1) end
  local function previous() arrow(-1) end
  local function enable() command(0xe79a) end
  check("empty",nextTab,"Rain.wav")
  check("empty back",previous,"Air.wav")
  local list = child(1001)
  r.JS_ListView_SetItemState(list,-1,0,3)
  r.JS_ListView_SetItemState(list,1,3,3)
  wait(.7)
  assert(preview():find("Rain.wav",1,true), "Normal selection did not load Rain")
  r.JS_ListView_SetItemState(list,-1,0,3)
  r.JS_ListView_SetItemState(list,0,3,3)
  wait(.7)
  assert(preview():find("Air.wav",1,true))
  check("playing",nextTab,"Rain.wav",true)
  command(1010)
  wait(.4)
  check("paused",previous,"Air.wav")
  command(1009)
  wait(.4)
  check("stopped",nextTab,"Rain.wav")
  enable()
  wait(.4)
  check("enable",enable,"Rain.wav")
  command(40015)
  wait(.4)
  assert(mode(40015)==1)
  check("show peaks",previous,"Air.wav")
  check("show peaks back",nextTab,"Rain.wav")
end
local task = coroutine.create(test)
local function run()
  local ok, err = coroutine.resume(task)
  if ok and coroutine.status(task)~="dead" then return r.defer(run) end
  note(ok and "PASS" or "FAIL",tostring(err or ""))
  log:close()
  r.defer(function() r.Main_OnCommand(40004,0) end)
end
run()
