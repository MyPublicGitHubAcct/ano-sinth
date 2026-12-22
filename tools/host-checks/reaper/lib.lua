-- Helpers for checking Brutalis in REAPER by script (ReaScript, Lua 5.4).
-- See docs/plugin/host-checks.md, "Running REAPER by script".
--
-- Results are written as "key<TAB>value" lines with M.put. Nothing here
-- prints a plug-in's class ID or its state chunk: both hold the identity
-- codes, so never print or save them outside build/.

local M = {}

M.out = nil

-- The format the helpers insert: "VST3" or "AU" (BRUTALIS_KIND).
M.kind = os.getenv("BRUTALIS_KIND") or "VST3"

function M.open(path)
  M.out = io.open(path, "w")
end

function M.put(key, value)
  if not M.out then return end
  M.out:write(tostring(key), "\t", tostring(value), "\n")
  M.out:flush()
end

function M.close()
  if M.out then M.out:close() end
  M.out = nil
end

-- A new track at the end, its FX Brutalis in the given format ("VST3" or
-- "AU", default M.kind). Returns the track and the FX's index (-1 if absent).
function M.track_with(kind, name)
  kind = kind or M.kind
  local idx = reaper.CountTracks(0)
  reaper.InsertTrackAtIndex(idx, true)
  local tr = reaper.GetTrack(0, idx)
  if name then reaper.GetSetMediaTrackInfo_String(tr, "P_NAME", name, true) end
  local fx = reaper.TrackFX_AddByName(tr, kind .. ":Brutalis", false, -1)
  return tr, fx
end

function M.param_index(tr, fx, wanted)
  local n = reaper.TrackFX_GetNumParams(tr, fx)
  for i = 0, n - 1 do
    local _, name = reaper.TrackFX_GetParamName(tr, fx, i, "")
    if name == wanted then return i end
  end
  return -1
end

function M.param_text(tr, fx, p)
  local _, t = reaper.TrackFX_GetFormattedParamValue(tr, fx, p, "")
  return t
end

-- A MIDI item from `from` to `to` seconds; notes {pitch, start, end, vel},
-- ccs {time, cc, value}, programs {time, program}.
function M.midi_item(tr, from, to, notes, ccs, programs)
  local item = reaper.CreateNewMIDIItemInProj(tr, from, to, false)
  local take = reaper.GetActiveTake(item)
  local function ppq(t) return reaper.MIDI_GetPPQPosFromProjTime(take, t) end
  for _, n in ipairs(notes or {}) do
    reaper.MIDI_InsertNote(take, false, false, ppq(n[2]), ppq(n[3]), 0, n[1], n[4] or 100, true)
  end
  for _, c in ipairs(ccs or {}) do
    reaper.MIDI_InsertCC(take, false, false, ppq(c[1]), 0xB0, 0, c[2], c[3])
  end
  for _, p in ipairs(programs or {}) do
    reaper.MIDI_InsertCC(take, false, false, ppq(p[1]), 0xC0, 0, p[2], 0)
  end
  reaper.MIDI_Sort(take)
  return item, take
end

-- Render the master mix of [from, to] to dir/name.wav (32-bit float,
-- stereo, 48 kHz), with REAPER's own tail option on or off.
function M.render(dir, name, from, to, tail_ms)
  os.remove(dir .. "/" .. name .. ".wav")
  reaper.GetSetProjectInfo(0, "RENDER_SETTINGS", 0, true)       -- master mix
  reaper.GetSetProjectInfo(0, "RENDER_BOUNDSFLAG", 0, true)     -- custom time bounds
  reaper.GetSetProjectInfo(0, "RENDER_STARTPOS", from, true)
  reaper.GetSetProjectInfo(0, "RENDER_ENDPOS", to, true)
  reaper.GetSetProjectInfo(0, "RENDER_SRATE", 48000, true)
  reaper.GetSetProjectInfo(0, "RENDER_CHANNELS", 2, true)
  reaper.GetSetProjectInfo(0, "RENDER_ADDTOPROJ", 0, true)
  if tail_ms and tail_ms > 0 then
    reaper.GetSetProjectInfo(0, "RENDER_TAILFLAG", 0xFF, true)
    reaper.GetSetProjectInfo(0, "RENDER_TAILMS", tail_ms, true)
  else
    reaper.GetSetProjectInfo(0, "RENDER_TAILFLAG", 0, true)
    reaper.GetSetProjectInfo(0, "RENDER_TAILMS", 0, true)
  end
  reaper.GetSetProjectInfo_String(0, "RENDER_FILE", dir, true)
  reaper.GetSetProjectInfo_String(0, "RENDER_PATTERN", name, true)
  -- WAV, 32-bit float.
  reaper.GetSetProjectInfo_String(0, "RENDER_FORMAT", "ZXZhdyAAAQ==", true)
  reaper.Main_OnCommand(42230, 0) -- render, most recent settings, auto-close
  return dir .. "/" .. name .. ".wav"
end

-- Run steps one after another; a step returns a number of seconds to wait
-- before the next one (nil or 0 for none). Waiting is done with defer, so
-- REAPER keeps running (playback, the editor's timer) meanwhile.
function M.sequence(steps, done)
  local i = 1
  local resume_at = 0
  local function tick()
    if reaper.time_precise() < resume_at then
      reaper.defer(tick)
      return
    end
    if i > #steps then
      if done then done() end
      return
    end
    local ok, wait = pcall(steps[i])
    if not ok then
      M.put("error.step" .. i, wait)
      wait = 0
    end
    i = i + 1
    resume_at = reaper.time_precise() + (wait or 0)
    reaper.defer(tick)
  end
  reaper.defer(tick)
end

-- Save (if a path is given) and quit, from REAPER's main loop: a quit asked
-- for while a startup script is still running is ignored.
function M.quit(project_path)
  local t0 = reaper.time_precise()
  local function later()
    if reaper.time_precise() - t0 < 0.5 then reaper.defer(later) return end
    if project_path then
      reaper.Main_SaveProjectEx(0, project_path, 0)
      M.put("saved", reaper.file_exists(project_path))
    end
    M.close()
    reaper.Main_OnCommand(40004, 0) -- File: Quit REAPER
  end
  reaper.defer(later)
end


-- A new project's settings: 48 kHz, the master muted (so nothing sounds;
-- real-time passes are recorded from a track's output, which the master's
-- mute doesn't reach), and recordings kept in the work folder.
function M.project(work)
  reaper.GetSetProjectInfo(0, "PROJECT_SRATE", 48000, true)
  reaper.GetSetProjectInfo(0, "PROJECT_SRATE_USE", 1, true)
  reaper.GetSetProjectInfo_String(0, "RECORD_PATH", work .. "/rec", true)
  reaper.SetMediaTrackInfo_Value(reaper.GetMasterTrack(0), "B_MUTE", 1)
end

-- Set a parameter by name to a normalized value; returns the host's text for it.
function M.set(tr, fx, name, norm)
  local p = M.param_index(tr, fx, name)
  if p < 0 then error("no parameter " .. name) end
  reaper.TrackFX_SetParamNormalized(tr, fx, p, norm)
  return M.param_text(tr, fx, p)
end

function M.get(tr, fx, name)
  local p = M.param_index(tr, fx, name)
  return reaper.TrackFX_GetParamNormalized(tr, fx, p), M.param_text(tr, fx, p)
end

-- Select a program and wait for a block to take the load (a selection is a
-- load the next block takes; a parameter written before then is overwritten).
function M.select(tr, fx, index, seconds)
  reaper.TrackFX_SetPresetByIndex(tr, fx, index)
  M.wait(seconds or 0.25)
end

-- Busy-wait on the main thread; the audio thread keeps running blocks, but
-- the editor's timer doesn't tick. For longer waits return seconds from a
-- server command, or use M.sequence.
function M.wait(seconds)
  local t = reaper.time_precise() + seconds
  while reaper.time_precise() < t do end
end

-- The procedure's "Long tail" patch: Init, then the reverb on at Size 10 and
-- Dry/Wet 50 %, and AmpEnv A Release at 5.0 (about 1 s: 25 s x 0.5^4.64).
-- On a fresh instance only: its slot 1 (index 0) is Init, unedited. A slot
-- keeps its edits when another is chosen, so choosing Init again doesn't reset it.
function M.long_tail(tr, fx)
  M.set(tr, fx, "Reverb On", 1)
  M.set(tr, fx, "Reverb Size", 1)
  M.set(tr, fx, "Reverb Dry/Wet", 0.5)
  M.set(tr, fx, "AmpEnv A Release", 0.5)
end

-- A track that records `src`'s output in real time (a send into it, its
-- record mode "output (stereo)"), armed.
function M.recorder(src, name)
  local idx = reaper.CountTracks(0)
  reaper.InsertTrackAtIndex(idx, true)
  local rec = reaper.GetTrack(0, idx)
  reaper.GetSetMediaTrackInfo_String(rec, "P_NAME", name or "rec", true)
  reaper.CreateTrackSend(src, rec)
  reaper.SetMediaTrackInfo_Value(rec, "I_RECINPUT", 0)
  reaper.SetMediaTrackInfo_Value(rec, "I_RECMODE", 1)
  reaper.SetMediaTrackInfo_Value(rec, "I_RECMON", 0)
  reaper.SetMediaTrackInfo_Value(rec, "I_RECARM", 1)
  return rec
end

-- The file of the last item recorded on a track.
function M.recorded_file(tr)
  local n = reaper.CountTrackMediaItems(tr)
  if n == 0 then return "" end
  local item = reaper.GetTrackMediaItem(tr, n - 1)
  local take = reaper.GetActiveTake(item)
  if not take then return "" end
  return reaper.GetMediaSourceFileName(reaper.GetMediaItemTake_Source(take), "")
end

function M.disarm_all()
  for i = 0, reaper.CountTracks(0) - 1 do
    reaper.SetMediaTrackInfo_Value(reaper.GetTrack(0, i), "I_RECARM", 0)
  end
end

return M
