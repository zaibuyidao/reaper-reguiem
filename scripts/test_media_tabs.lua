-- Run twice with an isolated Windows REAPER profile named RequiemTabsTest.
-- Requires JS_ReaScriptAPI, a floating Media Explorer in details view and
-- Requiem with Similarity. The second launch verifies the persisted session.
local r = reaper
local root = r.GetResourcePath()
assert(root:match("[/\\]RequiemTabsTest$"), "Use a disposable RequiemTabsTest profile")
local output = assert(io.open(root.."/tabs-test.txt", "a"))
local function wait(seconds)
  local untilTime = r.time_precise() + seconds
  repeat coroutine.yield() until r.time_precise() >= untilTime
end
local function child(parent, id)
  return assert(r.JS_Window_FindChildByID(parent, id), id)
end
local function send(hwnd, msg, a, b, c, d)
  return r.JS_WindowMessage_Send(hwnd, msg, a or 0, b or 0, c or 0, d or 0)
end
local function click(hwnd, x, y, delay)
  send(hwnd, "WM_LBUTTONDOWN", 1, 0, math.floor(x), math.floor(y))
  send(hwnd, "WM_LBUTTONUP", 0, 0, math.floor(x), math.floor(y))
  wait(delay or .4)
end
local function test()
  local function session()
    local file = io.open(root.."/Requiem/Data/MediaExplorerTabs.json", "rb")
    if not file then return end
    local data = file:read("*a")
    file:close()
    return data
  end
  local function enabled() return r.GetExtState("Requiem", "EnableTabs") == "1" end
  local restart = session() ~= nil
  local explorer = assert(r.OpenMediaExplorer("", false))
  wait(1)
  local function toggle()
    send(explorer, "WM_COMMAND", 0xe79a)
    wait(.55)
  end
  assert(enabled() == restart, "Expected default off and persistent opt-in")
  if not enabled() then
    assert(not r.JS_Window_FindChildByID(explorer, 0x72c2) and not session())
    toggle()
    assert(enabled())
  end
  local strip = child(explorer, 0x72c2)
  local side = child(explorer, 0x72d0)
  local modes = child(side, 0x72d1)
  local search = child(explorer, 1015)
  local _, width, height = r.JS_Window_GetClientSize(strip)
  local _, _, modeHeight = r.JS_Window_GetClientSize(modes)
  assert(width >= 12*height, "Use a wider Media Explorer")
  -- Find the rendered + from the right, independent of the font, titles and
  -- which tabs are visible. Its two strokes meet above a plain background.
  local function plusX()
    local image = r.JS_LICE_CreateBitmap(true, width, height)
    local dc = r.JS_GDI_GetClientDC(strip)
    r.JS_GDI_Blit(r.JS_LICE_GetDC(image), 0, 0, dc, 0, 0, width, height)
    r.JS_GDI_ReleaseDC(strip, dc)
    local y, d = math.floor(height/2), math.max(2, math.floor(height/7))
    local function pixel(x, dy) return r.JS_LICE_GetPixel(image, x, y+dy) end
    local center
    for x=width-1-d,2*height,-1 do
      local ink = pixel(x, 0)
      if ink ~= pixel(x-d, -d) and ink == pixel(x-d, 0) and ink == pixel(x+d, 0)
          and ink == pixel(x, -d) and ink == pixel(x, d) then
        center = x
        break
      end
    end
    r.JS_LICE_DestroyBitmap(image)
    assert(center, "Could not locate the new tab button")
    return center
  end
  local function add()
    click(strip, plusX(), height/2)
  end
  local function arrow(direction, delay)
    click(strip, height*(direction < 0 and .5 or 1.5), height/2, delay)
  end
  local function mode() return send(modes, "0x130B") end
  local function ucs() return child(side, 0x72d3) end
  local function draft() return child(child(side, 0x72d8), 0x72e7) end
  if not restart then
    local function searchWidth(text)
      r.JS_Window_SetTitle(search, text)
      send(explorer, "WM_COMMAND", 1015, 5, r.JS_Window_AddressFromHandle(search))
      wait(.55)
      assert(r.JS_Window_GetTitle(search) == text)
      return plusX() - math.floor(2.5*height)
    end
    local long = searchWidth(string.rep("thunder", 8))
    assert(long == searchWidth(string.rep("thunder", 16)) and long <= 6*height + 1)
    assert(searchWidth("water") < long, "Short titles should shrink the tab")
    add()
    assert(mode() == 0 and r.JS_Window_GetTitle(search) == "")
    click(modes, 86, modeHeight/2)
    r.JS_Window_SetTitle(ucs(), "metal")
    wait(.35)
    add()
    click(modes, 153, modeHeight/2)
    r.JS_Window_SetTitle(draft(), "crystal bells")
    wait(.3)
  end
  assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  arrow(-1)
  assert(mode() == 1 and r.JS_Window_GetTitle(ucs()) == "metal")
  arrow(-1)
  assert(mode() == 0 and r.JS_Window_GetTitle(search) == "water")
  arrow(1)
  arrow(1)
  -- Drag an inactive tab across the other two, then put it back. A drag
  -- changes order without activating the source or losing the current draft.
  local function drag(from, to)
    local y = math.floor(height/2)
    send(strip, "WM_LBUTTONDOWN", 1, 0, math.floor(from), y)
    for i=1,8 do
      send(strip, "WM_MOUSEMOVE", 1, 0, math.floor(from+(to-from)*i/8), y)
    end
    send(strip, "WM_LBUTTONUP", 0, 0, math.floor(to), y)
    wait(.35)
    assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  end
  drag(2.5*height, plusX()-height)
  arrow(1)
  assert(mode() == 0 and r.JS_Window_GetTitle(search) == "water")
  arrow(-1)
  drag(plusX()-1.5*height, 2.2*height)
  arrow(-1)
  assert(mode() == 1 and r.JS_Window_GetTitle(ucs()) == "metal")
  arrow(1)
  -- Force overflow, then remove the added tabs without changing the three originals.
  local extra = math.floor(width/(3*height)) + 1
  for i=1,extra do add() end
  for i=1,extra do arrow(-1, .055) end
  wait(.4)
  assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  for i=1,extra do arrow(1, .055) end
  for i=1,extra do
    click(strip, plusX() - height*.9, height/2, .1)
  end
  wait(.6)
  assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  toggle()
  assert(not enabled() and not r.JS_Window_FindChildByID(explorer, 0x72c2))
  assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  local saved = assert(session())
  r.JS_Window_SetTitle(draft(), "single view")
  wait(.9)
  assert(session() == saved, "Disabled tabs overwrote saved session")
  -- Disable again before the deferred startup restore has run.
  send(explorer, "WM_COMMAND", 0xe79a)
  toggle()
  assert(not enabled() and not r.JS_Window_FindChildByID(explorer, 0x72c2))
  assert(r.JS_Window_GetTitle(draft()) == "single view" and session() == saved)
  toggle()
  assert(enabled() and child(explorer, 0x72c2))
  assert(mode() == 2 and r.JS_Window_GetTitle(draft()) == "crystal bells")
  return restart and "restart" or "create"
end
local task = coroutine.create(test)
local function pump()
  local ok, result = coroutine.resume(task)
  if not ok or coroutine.status(task) == "dead" then
    output:write(ok and "PASS " or "FAIL ", tostring(result), "\n")
    output:close()
    r.defer(function() r.Main_OnCommand(40004, 0) end)
  else
    r.defer(pump)
  end
end
pump()
