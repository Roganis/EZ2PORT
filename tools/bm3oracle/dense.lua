-- Coin up, get through the entry screens, then STOP TOUCHING IT.
--
-- Four runs that pressed something every second or two never left song select:
-- on that screen Start toggles DOUBLE and the pedal toggles TRANSLUCENT, so
-- pressing things is not choosing a song, and it may well be holding the
-- select timer open. An arcade cabinet left alone decides for itself, so this
-- presses Start a few times to get past the entry screens and then goes quiet.
local S = {
    coin_at  = tonumber(os.getenv("COIN_AT")   or "2400"),
    quiet_at = tonumber(os.getenv("QUIET_AT")  or "3600"),
    stop_at  = tonumber(os.getenv("STOP_AT")   or "72000"),
    shot_from  = tonumber(os.getenv("SHOT_FROM")  or "3600"),
    shot_every = tonumber(os.getenv("SHOT_EVERY") or "300"),
}
local mach, frame, F, held = manager.machine, 0, nil, {}

local function press(name, n)
    if F == nil then
        F = {}
        for _, p in pairs(mach.ioport.ports) do
            for nm, f in pairs(p.fields) do F[nm] = f end
        end
    end
    if F[name] then
        F[name]:set_value(1)
        held[name] = frame + (n or 8)
    end
end

emu.register_frame_done(function()
    frame = frame + 1
    for nm, until_f in pairs(held) do
        if frame >= until_f then F[nm]:set_value(0); held[nm] = nil end
    end
    if frame == S.coin_at then press("Coin 1", 10) end
    if frame > S.coin_at and frame < S.quiet_at and frame % 180 == 0 then
        press("1 Player Start", 12)
    end
    if frame >= S.shot_from and frame <= S.stop_at and frame % S.shot_every == 0 then
        mach.video:snapshot()
    end
    if frame >= S.stop_at then mach:exit() end
end, "quiet")
print("timeout.lua: coin " .. S.coin_at .. ", quiet after " .. S.quiet_at)
