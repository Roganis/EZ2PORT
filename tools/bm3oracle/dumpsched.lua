-- Read the BACKGROUND CHANGE SCHEDULES out of the running machine.
--
-- Every song carries either one authored scene path or a SCHEDULE: a list the
-- engine walks as the measure counter climbs, replacing the background each
-- time it passes an entry (FUN_80079ed0). 274 of the 312 song-table entries
-- have one, and they live at 0x801089ac..0x8010cf84 - just past the end of the
-- 1 MiB RAM dump everything else was reverse-engineered from, which is why
-- nothing knew they existed.
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local FROM, TO = 0x80108000, 0x8010d000
local OPTABLE = 0x800e560c
local out = io.open(os.getenv("PROBE_OUT") or "/tmp/bm3sched.bin", "wb")
local done, frame = false, 0

emu.register_frame_done(function()
    frame = frame + 1
    if done then return end
    if mem:read_u32(OPTABLE) ~= 0x80044dbc then return end   -- not unpacked yet
    -- WAIT UNTIL A SONG IS ACTUALLY PLAYING. The region is empty at boot: the
    -- schedules are loaded with the song, not built into the executable, which
    -- is the other reason nothing knew they were there.
    if frame < tonumber(os.getenv("DUMP_AT") or "30000") then return end
    local t = {}
    for a = FROM, TO - 1 do
        t[#t+1] = string.char(mem:read_u8(a))
        if #t > 4096 then out:write(table.concat(t)); t = {} end
    end
    out:write(table.concat(t))
    out:close()
    done = true
    print(string.format("dumped %#x..%#x at frame %d", FROM, TO, frame))
    manager.machine:exit()
end, "dump")
print("dumpsched.lua armed")
