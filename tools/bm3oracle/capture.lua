-- Drive beatmania III far enough to see a background, and photograph it.
--
-- MAME runs this with -autoboot_script. There is no keyboard here: the script
-- holds the machine's own inputs down for a few frames at scheduled moments,
-- which is the same thing a person at the cabinet does and the only thing that
-- works without a window to type into.
--
-- The schedule below is deliberately crude. Booting a Firebeat takes a long
-- time (it checks its drives), and the exact frame a menu appears on is not
-- worth predicting: instead this presses START every couple of seconds for the
-- whole run, which advances every screen that wants advancing and is harmless
-- on the ones that do not, and photographs continuously once past the boot.
local S = { }
S.shots_from   = tonumber(os.getenv("SHOT_FROM")   or "3600")
S.shots_every  = tonumber(os.getenv("SHOT_EVERY")  or "60")
S.stop_at      = tonumber(os.getenv("STOP_AT")     or "36000")
S.coin_at      = tonumber(os.getenv("COIN_AT")     or "1800")

local mach = manager.machine
local frame = 0
local held = {}

local function fields()
    local out = {}
    for _, port in pairs(mach.ioport.ports) do
        for name, field in pairs(port.fields) do
            out[name] = field
        end
    end
    return out
end

local F = nil

local function press(name, frames)
    if F == nil then F = fields() end
    local f = F[name]
    if f == nil then return false end
    held[name] = { field = f, until_frame = frame + (frames or 4) }
    f:set_value(1)
    return true
end

local function release_due()
    for name, h in pairs(held) do
        if frame >= h.until_frame then
            h.field:set_value(0)
            held[name] = nil
        end
    end
end

local function tick()
    frame = frame + 1
    release_due()

    if frame == S.coin_at then
        for _, n in ipairs({"Coin 1", "Coin A", "Service Coin", "Service"}) do
            press(n, 6)
        end
    end
    -- a nudge every two seconds, on every button a Firebeat cabinet has
    if frame > S.coin_at and frame % 120 == 0 then
        for _, n in ipairs({"P1 Start", "Start 1", "1 Player Start",
                            "P1 Button 1", "P1 Effect", "P1 Select L"}) do
            press(n, 6)
        end
    end
    if frame >= S.shots_from and frame % S.shots_every == 0 then
        mach.video:snapshot()
    end
    if frame >= S.stop_at then
        mach:exit()
    end
end

emu.register_frame_done(tick, "frame")
print("capture.lua armed: coin at " .. S.coin_at ..
      ", shots from " .. S.shots_from .. " every " .. S.shots_every ..
      ", stop at " .. S.stop_at)
