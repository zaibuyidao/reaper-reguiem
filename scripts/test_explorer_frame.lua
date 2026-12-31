-- Windows REAPER, JS_ReaScriptAPI and a disposable RequiemFrameTest profile.
-- Launch three times with the same profile and a floating Media Explorer.
-- The first two runs quit REAPER while minimized and maximized respectively.
local r = reaper
local root = r.GetResourcePath()
assert(root:match("[/\\]RequiemFrameTest$") and r.GetOS():match("Win"), "Use an isolated Windows profile")
local log = assert(io.open(root.."/frame-test.txt","a"))
local function note(...)
  log:write(table.concat({...}," | "),"\n")
  log:flush()
end
local function wait(seconds)
  local deadline = r.time_precise()+seconds
  repeat coroutine.yield() until r.time_precise() >= deadline
end
local function test()
  local stage = tonumber(r.GetExtState("FrameTest","stage")) or 1
  note(r.GetAppVersion(),"stage",stage)
  local e
  local function open()
    e = assert(r.OpenMediaExplorer("",false))
    wait(1)
    assert(r.JS_Window_FindChildByID(e,0x72d0),"Requiem sidebar missing")
  end
  local function rect()
    local ok,x,y,a,b = r.JS_Window_GetRect(e)
    assert(ok)
    note(x,y,a,b)
    return table.concat({x,y,a,b},","),a-x,b-y
  end
  local function system(cmd)
    r.JS_WindowMessage_Send(e,"WM_SYSCOMMAND",cmd,0,0,0)
    wait(.4)
  end
  local function dock()
    r.JS_WindowMessage_Send(e,"WM_COMMAND",40008,0,0,0)
    wait(.4)
    open()
  end
  open()
  assert(r.DockIsChildOfDock(e)<0)
  local normal = r.GetExtState("FrameTest","normal")
  if stage==1 then
    r.JS_Window_SetPosition(e,90,95,1010,600)
    wait(.4)
    local width,height
    normal,width,height = rect()
    r.SetExtState("FrameTest","normal",normal,true)
    system(0xf020)
    local _,_,small = rect()
    assert(small<height,"minimize failed")
    system(0xf120)
    assert(rect()==normal,"restore from minimized")
    system(0xf030)
    local _,large = rect()
    assert(large>width,"maximize failed")
    system(0xf120)
    assert(rect()==normal,"restore from maximized")
    system(0xf030)
    dock()
    assert(r.DockIsChildOfDock(e)>=0,"dock failed")
    dock()
    assert(r.DockIsChildOfDock(e)<0 and rect()==normal,"undock lost normal bounds")
    system(0xf020)
    system(0xf060)
    assert(not r.JS_Window_IsWindow(e) or not r.JS_Window_IsVisible(e),"close failed")
    open()
    assert(rect()==normal,"reopen lost normal bounds")
    system(0xf020)
  else
    assert(rect()==normal,"restart lost normal bounds")
    if stage==2 then system(0xf030) end
  end
  r.SetExtState("FrameTest","stage",tostring(stage%3+1),true)
end
local task = coroutine.create(test)
local function run()
  local ok,err = coroutine.resume(task)
  if ok and coroutine.status(task)~="dead" then return r.defer(run) end
  note(ok and "PASS" or "FAIL",tostring(err or ""))
  log:close()
  r.defer(function() r.Main_OnCommand(40004,0) end)
end
run()
