-- The OPERATOR MENU, which needs only two buttons and never guesses.
--
-- Song select cannot be driven blind: its option panel eats Start and the
-- pedal, and a cabinet left alone there waits for ever. The test menu is the
-- opposite - it exists to be worked by a technician with Test and Service
-- alone, it is the same on every machine, and Bemani menus carry a sound and
-- graphics check that plays assets without a credit.
--
-- This opens it and then presses Service (move) and Test (choose) on a slow
-- alternating cycle, photographing as it goes, so the menu tree can be read
-- off the snapshots and driven deliberately afterwards.
local S = {
    test_at  = tonumber(os.getenv("TEST_AT")  or "2400"),
    period   = tonumber(os.getenv("PERIOD")   or "240"),
    stop_at  = tonumber(os.getenv("STOP_AT")  or "36000"),
    shot_every = tonumber(os.getenv("SHOT_EVERY") or "120"),
}
local mach, frame, F, held = manager.machine, 0, nil, {}
local step = 0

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
    if frame == S.test_at then press("Test", 20) end
    if frame > S.test_at + 600 and frame % S.period == 0 then
        step = step + 1
        -- three nudges down the list, then choose: enough to walk any menu
        if step % 4 == 0 then press("Test", 12) else press("Service", 12) end
    end
    if frame > S.test_at and frame % S.shot_every == 0 then mach.video:snapshot() end
    if frame >= S.stop_at then mach:exit() end
end, "test")
print("test.lua: Test at " .. S.test_at)
