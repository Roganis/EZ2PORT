-- WHERE IS IT WAITING? Sample the program counter while the game sits on a
-- screen, and the hot addresses name the function that is stuck. Guessing at
-- buttons has cost five runs; the game's own code says what it wants, and
-- every address here can be looked up in the Ghidra project.
local S = {
    coin_at = tonumber(os.getenv("COIN_AT") or "2400"),
    from    = tonumber(os.getenv("SAMPLE_FROM") or "5400"),
    stop_at = tonumber(os.getenv("STOP_AT") or "18000"),
}
local mach, cpu = manager.machine, manager.machine.devices[":maincpu"]
local out = io.open(os.getenv("PROBE_OUT") or "/tmp/bm3pc.txt", "w")
local frame, F, held, hits = 0, nil, {}, {}

local function press(name, n)
    if F == nil then
        F = {}
        for _, p in pairs(mach.ioport.ports) do
            for nm, f in pairs(p.fields) do F[nm] = f end
        end
    end
    if F[name] then F[name]:set_value(1); held[name] = frame + (n or 10) end
end

emu.register_frame_done(function()
    frame = frame + 1
    for nm, u in pairs(held) do
        if frame >= u then F[nm]:set_value(0); held[nm] = nil end
    end
    if frame == S.coin_at then press("Coin 1", 10) end
    if frame > S.coin_at and frame < S.coin_at + 1200 and frame % 180 == 0 then
        press("1 Player Start", 12)
    end
    if frame >= S.from then
        -- the PC at one moment a frame: over thousands of frames that is a
        -- fair sample of where the main loop spends itself
        local pc = cpu.state["PC"].value
        local k = string.format("%08x", pc & 0xffff0000)
        hits[k] = (hits[k] or 0) + 1
        local e = string.format("%08x", pc)
        hits[e] = (hits[e] or 0) + 1
    end
    if frame >= S.stop_at then
        local rows = {}
        for k, v in pairs(hits) do rows[#rows+1] = {k, v} end
        table.sort(rows, function(a, b) return a[2] > b[2] end)
        for i = 1, math.min(#rows, 60) do
            out:write(string.format("%s %d\n", rows[i][1], rows[i][2]))
        end
        out:close()
        mach:exit()
    end
end, "pc")
print("pc.lua: sampling from frame " .. S.from)
