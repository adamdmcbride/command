-- XP-0: times every simulation frame of headless Recoil (wall and process CPU)
-- between consecutive GameFrame call-ins; changes no synced state except what
-- the oracle widget also asked for ("cheat 1" at engine frame 45 in live runs).
function widget:GetInfo()
	return { name = "XP0 Timer", desc = "frame times", author = "xp0", license = "GPL v2 or later", layer = 0, enabled = true }
end

local OUT = "xp0_out/"
local frames, cheatFrame, first, prevT, prevC, prevS, done
local rows = {}
local counts = {}
local speedAsked = 0

function widget:Initialize()
	Spring.CreateDir(OUT)
	frames = tonumber(Spring.GetConfigString("Xp0Frames", "0")) or 0
	cheatFrame = tonumber(Spring.GetConfigString("Xp0CheatFrame", "-1")) or -1
	Spring.Echo("[xp0] frames=" .. frames .. " cheat=" .. cheatFrame)
end

local function finish(n)
	done = true
	local f = io.open(OUT .. "frames.txt", "wb")
	for i = 1, #rows do f:write(rows[i], "\n") end
	f:close()
	f = io.open(OUT .. "counts.txt", "wb")
	for i = 1, #counts do f:write(counts[i], "\n") end
	f:close()
	f = io.open(OUT .. "done.txt", "wb"); f:write("ok ", tostring(first), " ", tostring(n), "\n"); f:close()
	Spring.SendCommands("quitforce")
end

function widget:GameFrame(n)
	if done then return end
	local t = Spring.GetTimerMicros()
	local c = os.clock()
	-- Recoil's own "Sim" timer (Game.cpp SCOPED_SPECIAL_TIMER, recorded even with the
	-- profiler off): its total grows when a frame's simulation block ends, after this
	-- call-in, so the difference to the last call-in is the previous frame's Sim block
	local s = Spring.GetProfilerTimeRecord("Sim", false)
	if first == nil then first = n end
	if prevT ~= nil then
		rows[#rows + 1] = string.format("%d %.4f %.4f %.4f", n, Spring.DiffTimers(t, prevT, true, true), (c - prevC) * 1000.0, s - prevS)
	end
	prevS = s
	if n == cheatFrame then Spring.SendCommands("cheat 1") end
	-- run as fast as the machine allows (the server's limits, then the user speed)
	if speedAsked < 3 and n >= 2 and n % 10 == 0 then
		speedAsked = speedAsked + 1
		Spring.SendCommands("setmaxspeed 1000")
		Spring.SendCommands("setspeed 1000")
	end
	if n % 300 == 0 then counts[#counts + 1] = n .. " " .. #Spring.GetAllUnits() end
	if n - first >= frames then finish(n) return end
	prevT = Spring.GetTimerMicros()
	prevC = os.clock()
end
