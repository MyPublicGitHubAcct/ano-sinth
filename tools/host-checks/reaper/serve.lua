-- The command server: keeps REAPER running and runs each command that
-- cmd.sh drops into work/cmd/<n>.lua, in order, writing its results to
-- work/cmd/<n>.out. Start it with `run.sh serve`.
--
-- A command is given L (lib.lua), G (a table kept between commands) and
-- reaper. It may return a number of seconds to wait, without blocking REAPER,
-- before G.after (if it set one) runs and its output is closed.
-- `G.quit = true` saves the project as work/last.rpp (so REAPER asks
-- nothing) and quits.
local here = debug.getinfo(1, "S").source:match("@(.*)/")
local L = dofile(here .. "/lib.lua")
local work = os.getenv("HOST_CHECKS_WORK") or (here .. "/work")
local dir = work .. "/cmd"
os.execute('mkdir -p "' .. dir .. '" && rm -f "' .. dir .. '"/*')
G = {}
L.project(work)

local n = 1
local busy_until = nil
local pending = nil

local function tick()
  if busy_until then
    if reaper.time_precise() < busy_until then
      reaper.defer(tick)
      return
    end
    busy_until = nil
    if pending then
      local ok, err = pcall(pending)
      if not ok then L.put("error.after", err) end
      pending = nil
    end
    L.put("done", n)
    L.close()
    os.rename(dir .. "/" .. n .. ".out.tmp", dir .. "/" .. n .. ".out")
    n = n + 1
  end
  if G.quit then
    -- Saving a copy leaves the project marked unsaved, and REAPER would ask at
    -- the quit; reopening the saved copy clears the mark.
    local last = work .. "/last.rpp"
    reaper.Main_SaveProjectEx(0, last, 0)
    reaper.Main_openProject("noprompt:" .. last)
    reaper.Main_OnCommand(40004, 0) -- File: Quit REAPER
    return
  end
  local path = dir .. "/" .. n .. ".lua"
  if reaper.file_exists(path) then
    L.open(dir .. "/" .. n .. ".out.tmp")
    local f = io.open(path)
    local code = f:read("a")
    f:close()
    local env = setmetatable({ L = L, G = G, reaper = reaper }, { __index = _G })
    local chunk, err = load(code, "cmd" .. n, "t", env)
    local wait = 0
    if not chunk then
      L.put("error.load", err)
    else
      local ok, r = pcall(chunk)
      if not ok then
        L.put("error.run", r)
      elseif type(r) == "number" then
        wait = r
      end
    end
    pending = G.after
    G.after = nil
    busy_until = reaper.time_precise() + wait
  end
  reaper.defer(tick)
end

reaper.defer(tick)
