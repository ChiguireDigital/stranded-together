# README screenshot (round 49, M15 G135): both players together, outdoors, in daylight under a clear sky.
#   pwsh -NoProfile -Command "& .\tools\testenv\Run-Batch.ps1 -Scenarios two-games-readme-shot -SeedSaves complete-100 -GuestSeed profile-only -Id m15-g135-shot -StartTestRunArgs @('-SettingsCfg','tools\testenv\settings-readme-shot.cfg','-GameSettings','tools\testenv\game-settings-readme-shot.cfg')"
# (the two .cfg files: graphics low's window and frame lines at 1920x1080 with AO / SSR on, and the graphics menu's quality 3.)
# The launcher's own Local test files (launcherini): the partner body real, the guest Fragile in her porter suit (her default
# look), name tags on; two games on one Steam account tag each other with the role ("Guest" above Fragile), never a Steam name.
# No dev overlay: the F9 menu stays closed; the only custom UI on screen is the name tag.
# The host clears the sky (dev_weather 0) and sets 10:00 (set_time_of_day): the guest's sky and clock follow his (bt_weather 2,
# time_sync). Both go to the river south-west of Lake Knot City (1350, 1050; picked from 4 places in the exploration run
# 20261206-203616): the guest 2.4 m to his left (the spawn's facing, rot rows [0.825 -0.566] [0.566 0.825]: forward (0.566,
# 0.825), right (0.825, -0.566)), both facing the same way. Each camera goes round (~180 deg) to look at both fronts (the
# over-the-shoulder camera sits to the player's right, so the partner on the left stays clear of it). Frames standing
# (the game shows its own blood gauge beside a Sam who stands still) and while both walk slowly towards their cameras
# (no gauge). Run 20261206-204037 had her on his right: her view was good (01-guest-front-b), his had her at the edge.
# Pass: every step (the screenshots are the product: docs/images/readme-two-players.png, readme-both-views.png).
# covers: partner-body name-tags self-view
role host
graphics low
timeout 360
launcherini local-test
start control 200
waitlog 60 \[vshare\] host: world ready
@guest waitlog 60 \[vshare\] guest: world ready
waitlog 60 \[sync\] partner body: real 'fragile_suit'
@guest waitlog 60 \[self\] showing 'fragile_suit' in place of Sam
action dev_weather 0
action set_time_of_day 10
wait 3000
goto 1350 1050
@guest goto 1348.18 1051.25
wait 4000
@both action log_positions
screenshot 00-host-behind
@guest screenshot 00-guest-behind
# both cameras round to the front
pad none 1300 rx=32767
@guest pad none 1300 rx=32767
wait 2500
screenshot 01-host-front
@guest screenshot 01-guest-front
pad none 150 rx=32767
@guest pad none 150 rx=32767
wait 2500
screenshot 02-host-front
@guest screenshot 02-guest-front
# both walk slowly towards their cameras (stick down: the cameras look at their fronts, so they keep facing them)
pad none 1 ly=-14000 keep
@guest pad none 1 ly=-14000 keep
wait 1200
screenshot 03-host-walk-a
@guest screenshot 03-guest-walk-a
wait 600
screenshot 03-host-walk-b
@guest screenshot 03-guest-walk-b
wait 600
screenshot 03-host-walk-c
@guest screenshot 03-guest-walk-c
pad none 0
@guest pad none 0
wait 3000
screenshot 04-host-stopped
@guest screenshot 04-guest-stopped
# the other side: her camera and his a little to the left
pad none 300 rx=-32767
@guest pad none 300 rx=-32767
wait 2500
screenshot 05-host-front
@guest screenshot 05-guest-front
pad none 1 ly=-14000 keep
@guest pad none 1 ly=-14000 keep
wait 1200
screenshot 06-host-walk-a
@guest screenshot 06-guest-walk-a
wait 700
screenshot 06-host-walk-b
@guest screenshot 06-guest-walk-b
pad none 0
@guest pad none 0
@both action log_positions
nolog \[dev\] goto #[0-9]+: NOT settled
@guest nolog \[dev\] goto #[0-9]+: NOT settled
@guest quit
wait 3000
quit
