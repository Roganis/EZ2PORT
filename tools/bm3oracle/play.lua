-- Coin up PROPERLY and start a song.
--
-- Five runs sat on the option panel because the machine was never in credit:
-- the screen says "1P PLAY 2 coin(s)", and one coin buys nothing. Insert
-- several, with a gap between them so each is counted as a separate coin, and
-- only then press Start.
local S = {
    coin_at  = tonumber(os.getenv("COIN_AT")   or "2400"),
    coins    = tonumber(os.getenv("COINS")     or "6"),
    coin_gap = tonumber(os.getenv("COIN_GAP")  or "30"),
    stop_at  = tonumber(os.getenv("STOP_AT")   or "72000"),
    shot_from  = tonumber(os.getenv("SHOT_FROM")  or "3000"),
    shot_every = tonumber(os.getenv("SHOT_EVERY") or "180"),
}
local mach, frame, F, held = manager.machine, 0, nil, {}
local coins_in = 0

local function press(name, n)
    if F == nil then
        F = {}
        for _, p in pairs(mach.ioport.ports) do
            for nm, f in pairs(p.fields) do F[nm] = f end
        end
    end
    if F[name] then F[name]:set_value(1); held[name] = frame + (n or 8) end
end

emu.register_frame_done(function()
    frame = frame + 1
    for nm, u in pairs(held) do
        if frame >= u then F[nm]:set_value(0); held[nm] = nil end
    end
    if frame >= S.coin_at and coins_in < S.coins and
       (frame - S.coin_at) % S.coin_gap == 0 then
        press("Coin 1", 8)
        coins_in = coins_in + 1
    end
    local after = S.coin_at + S.coins * S.coin_gap + 120
    if frame > after and frame % 240 == 0 then
        press("1 Player Start", 12)
    end
    if frame >= S.shot_from and frame % S.shot_every == 0 then
        mach.video:snapshot()
    end
    if frame >= S.stop_at then mach:exit() end
end, "play")
print("play.lua: " .. S.coins .. " coins from frame " .. S.coin_at)
