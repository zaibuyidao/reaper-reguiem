-- Windows REAPER with a disposable RequiemSavedSearchTest profile, JS_ReaScriptAPI and a wide
-- left sidebar, Enable Tabs off and the default Save Searches setting. Set shortcuts 0 and 1 to ProjectA.ReaperFileList and
-- ProjectB.ReaperFileList with labels DB: Project A and DB: Project B.
-- Run twice in the same profile to verify persistence across a restart.
local r = reaper
local root = r.GetResourcePath()
assert(root:match("[/\\]RequiemSavedSearchTest$"), "Use a disposable test profile")
local log = assert(io.open(root.."/saved-test.txt", "w"))
local function note(...)
  local parts = {...}
  for i,v in ipairs(parts) do parts[i]=tostring(v) end
  log:write(table.concat(parts, " | "), "\n")
  log:flush()
end
local function wait(seconds)
  local untilTime = r.time_precise() + seconds
  repeat coroutine.yield() until r.time_precise() >= untilTime
end
local function seed(db,names)
  r.RecursiveCreateDirectory(root.."/MediaDB",0)
  r.RecursiveCreateDirectory(root.."/Samples",0)
  local dbFile = assert(io.open(root.."/MediaDB/Project"..db..".ReaperFileList","w"))
  for _,name in ipairs(names) do
    local path = (root.."/Samples/"..name..".wav"):gsub("/",package.config:sub(1,1))
    local f = assert(io.open(path,"wb"))
    local n = 32000
    f:write(string.pack("<c4I4c4c4I4I2I2I4I4I2I2c4I4","RIFF",n+36,"WAVE",
      "fmt ",16,1,1,16000,32000,2,16,"data",n),string.rep("\0",n))
    f:close()
    dbFile:write(('FILE "%s" %d 0 %d 0\n'):format(path,n+44,os.time()))
  end
  dbFile:close()
end
local function saved()
  local f = io.open(root.."/Requiem/Data/SavedSearches.json","rb")
  if not f then return end
  local text = f:read("*a")
  f:close()
  return text
end
local function test()
  note(r.GetAppVersion())
  local firstRun = not saved()
  if firstRun then
    seed("A",{"Attack heavy","Attack light","Wind"})
    seed("B",{"Rain","Thunder","Attack distant"})
  end
  local e = assert(r.OpenMediaExplorer("",false))
  wait(1.5)
  local function child(id) return assert(r.JS_Window_FindChildByID(e,id),id) end
  local addr,search,list = child(1002),child(1015),child(1001)
  local function cmd(id)
    r.JS_WindowMessage_Send(e,"WM_COMMAND",id,0,0,0)
    wait(.6)
  end
  local function check(db,q,amount)
    local title = r.JS_Window_GetTitle(addr)
    local text = r.JS_Window_GetTitle(search)
    local n = r.JS_ListView_GetItemCount(list)
    note("results",title,text,n,r.JS_ListView_GetItemText(list,0,0))
    assert(title=="DB: Project "..db and text==q and n==amount,"wrong search results")
  end
  local function query(db,q,amount)
    cmd(db=="A" and 42100 or 42101)
    r.JS_Window_SetTitle(search,q)
    r.JS_WindowMessage_Send(e,"WM_COMMAND",1015,5,r.JS_Window_AddressFromHandle(search),0)
    wait(.7)
    check(db,q,amount)
  end
  local function pointer(h,x,y,y2,delay)
    r.JS_WindowMessage_Send(h,"WM_LBUTTONDOWN",1,0,x,y)
    if y2 then
      for i=1,8 do
        r.JS_WindowMessage_Send(h,"WM_MOUSEMOVE",1,0,x,y+(y2-y)*i//8)
        wait(.03)
      end
    end
    r.JS_WindowMessage_Send(h,"WM_LBUTTONUP",0,0,x,y2 or y)
    wait(delay or .7)
  end
  local function page()
    local side = child(0x72d0)
    local tabs = assert(r.JS_Window_FindChildByID(side,0x72d1))
    local _,w,h = r.JS_Window_GetClientSize(tabs)
    local function panel() return r.JS_Window_FindChildByID(side,0x7320) end
    for _,x in ipairs({217,245,275,305}) do
      if x>=w then break end
      if panel() and r.JS_Window_IsVisible(panel()) then break end
      pointer(tabs,x,h//2)
    end
    assert(panel() and r.JS_Window_IsVisible(panel()),"Save Searches page unavailable")
    local function row(i) return h+math.max(4,h//4)+(2*i+1)*h end
    return function(i,dest,delay) pointer(panel(),52,i and row(i) or h//2,dest and row(dest),delay) end
  end
  if firstRun then
    query("A","attack",2)
    local click = page()
    assert(not saved(),"automatic save")
    click()
    assert(saved():find("attack") and saved():find("ProjectA.ReaperFileList"))
    local previous = saved()
    query("B","rain",1)
    click = page()
    assert(previous==saved(),"existing record changed")
    click()
    assert(saved():find("attack")<saved():find("rain"))
    click(0,1)
    assert(saved():find("rain")<saved():find("attack"),"drag did not move item")
    check("B","rain",1)
    click(1)
    check("A","attack",2)
    click(0)
    check("B","rain",1)
    local snapshot = saved()
    cmd(0xe79b)
    assert(r.GetExtState("Requiem","EnableSavedSearches")=="0")
    assert(snapshot==saved())
    check("B","rain",1)
  else
    assert(r.GetExtState("Requiem","EnableSavedSearches")=="0")
    cmd(0xe79b)
    local click = page()
    click(1)
    check("A","attack",2)
    click(0)
    check("B","rain",1)
    -- Clearing immediately after a cross-library recall must stick.
    click(1,nil,.06)
    r.JS_Window_SetTitle(search,"")
    r.JS_WindowMessage_Send(e,"WM_COMMAND",1015,5,r.JS_Window_AddressFromHandle(search),0)
    wait(.7)
    check("A","",3)
  end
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
