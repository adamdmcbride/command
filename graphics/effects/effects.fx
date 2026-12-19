# The effects that come with the engine. A game loads its own the same way: blasts.load_text("effect mine\n flash size 3\n ...").
#
# An effect is a line "effect NAME" and then a line for each of its parts:
#   flash fire smoke dust sparks embers shock debris light scar haze
# One word already works; pairs of words after it change it. Sizes are metres, times seconds. A range 1..2 picks for each piece.
#   count 12      how many pieces at once           rate 20       or so many a second...
#   delay 0.1     when it starts                    for 2         ...for so long (0: until stopped)
#   life 0.5..1   how long each lasts               size 0.3..0.5 half its width when new
#   grow 2        how many times bigger it gets     speed 2..6    how fast it flies out
#   spread 40     within so many degrees of the effect's direction (180: every way); flat yes: along the ground
#   radius 0.3    how far from the middle it starts up 2          added speed along the effect's direction
#   gravity 9.8   falls (below 0: rises)            drag 2        slows down
#   spin -1..1    turns                             stretch 0.05  a spark's length: seconds of flight
#   color #ff9a3c what glows                        smoke #444444 what does not
#   bright 5      how much it glows (1: white)      heat 1        how hot fire starts (a scar: seconds it glows)
#   opacity 0.7   how thick                         wear 1        how much it breaks up as it ages
#   range 10      how far a light reaches           strength 1    how much haze bends

effect explosion
 flash size 3.6 bright 14 life 0.16..0.2
 shock size 0.6 grow 8 life 0.4
 fire count 20 size 0.5..0.9 speed 1.2..4.6 radius 0.4 life 0.6..1.2 up 1.2
 fire count 5 size 0.8..1 speed 0.2..0.8 radius 0.2 life 0.35..0.6 bright 4
 sparks count 42 speed 6..17 size 0.02..0.04 life 0.5..1.2
 smoke delay 0.12 count 10 size 0.7..1.1 speed 0.6..2 radius 0.6 life 1.8..3.4 up 1 smoke #57514b
 dust count 20 size 0.4..0.7 speed 4..7 radius 0.5
 debris count 12 speed 4..9
 embers delay 0.1 count 14 speed 1..3 radius 0.8
 light range 16 bright 9 life 0.6
 scar size 2.2..2.6
 haze size 5 life 0.45

effect small_explosion
 flash size 1.8 bright 10
 fire count 9 size 0.3..0.45 speed 0.6..2
 sparks count 18 speed 3..9
 smoke delay 0.08 count 4 smoke #6a645d
 light range 8 bright 5 life 0.35

effect big_explosion
 flash size 9 bright 20 life 0.24..0.3
 shock size 1.4 grow 11 life 0.7 bright 0.9
 fire count 34 size 1..1.9 speed 2..9 radius 1 life 0.9..2 up 3 bright 2.6
 fire count 10 size 1.8..2.4 speed 0.4..1.6 radius 0.6 life 0.5..0.9 bright 4.5
 fire delay 0.2 count 16 size 0.9..1.5 speed 1..3 radius 0.8 up 7 life 1..2
 sparks count 90 speed 10..30 size 0.03..0.06 life 0.8..1.8
 smoke delay 0.25 count 22 size 1.6..2.4 speed 1..4 radius 1.4 up 3 life 3..5 smoke #4a4540
 dust count 36 size 0.9..1.5 speed 9..15 radius 1.2 life 1.2..2.4
 debris count 26 speed 7..17 size 0.08..0.26
 embers delay 0.2 count 40 speed 2..6 radius 2 life 1.5..3
 light range 34 bright 14 life 1.1
 scar size 5..5.6 life 60
 haze size 13 life 0.6

effect plasma_burst
 flash size 2.4 bright 10 color #7fd8ff
 fire count 12 size 0.35..0.6 speed 1..3 color #3fb4ff smoke #20303c opacity 0.4 life 0.3..0.6 bright 3
 sparks count 26 speed 4..11 color #8fe0ff life 0.25..0.6 gravity 2
 shock grow 6 color #8fdcff life 0.3
 light range 10 bright 6 color #58c0ff life 0.35
 scar size 1 color #4fc0ff life 20

effect muzzle
 flash size 0.7 bright 12 life 0.06..0.08
 fire count 5 size 0.1..0.16 speed 3..8 spread 10 life 0.1..0.18 grow 1.6 bright 5 opacity 0.4
 sparks count 8 spread 16 speed 8..18 life 0.1..0.25 size 0.012..0.02
 smoke count 3 spread 12 size 0.12..0.18 speed 1..2.5 life 0.5..0.9 opacity 0.35
 light range 5 bright 3.5 life 0.09

effect impact
 flash size 0.5 bright 8 life 0.07..0.1
 sparks count 16 spread 70 speed 3..9 life 0.2..0.5 size 0.012..0.02
 dust count 8 flat no spread 60 size 0.1..0.18 speed 0.6..2 life 0.5..1 opacity 0.45
 debris count 3 size 0.02..0.05 speed 2..4 spread 50 life 0.8..1.4 heat 0.6
 light range 3 bright 2 life 0.12
 scar size 0.3..0.4 life 25 bright 2

effect burn
 fire rate 22 size 0.2..0.32 radius 0.22 speed 0.1..0.4 up 1.1 gravity -2.2 drag 1 life 0.5..0.9 grow 1.5 bright 2.4
 smoke rate 6 size 0.25..0.35 radius 0.15 speed 0.1..0.3 up 1.6 gravity -1 drag 0.5 life 1.8..2.8 smoke #3a3733 opacity 0.55
 embers rate 7 radius 0.3 speed 0.2..0.6 up 1.4

effect damage_smoke
 smoke rate 10 size 0.16..0.26 radius 0.1 speed 0.1..0.3 up 1.3 gravity -0.8 drag 0.6 life 1.4..2.4 grow 3.2 smoke #4a4641 opacity 0.6

effect debris
 debris count 14 size 0.05..0.2 speed 3..7
 dust count 8 size 0.2..0.3

effect shed
 fire count 2 size 0.18..0.4 speed 0.4..1.6 life 0.35..0.8 bright 2.5 opacity 0.6
 embers count 2 speed 0.6..2.5 size 0.04..0.08 life 0.5..1.2

effect beam_hit
 sparks rate 70 spread 75 speed 2..8 life 0.12..0.35 size 0.012..0.02

effect lightning_strike
 flash size 2.6 bright 9 life 0.25 color #c8d8ff
 sparks count 26 spread 80 speed 6..16 life 0.3..0.8
 dust count 8 size 0.5..0.8 speed 3..5 opacity 0.35
 scar size 1.4..1.8 bright 4

effect huge_explosion
 flash size 24 bright 26 life 0.4..0.5
 shock size 3 grow 16 life 1.4
 fire count 50 size 2.2..4 speed 4..15 radius 2 life 1.4..3 up 5 bright 3
 fire delay 0.3 for 2.4 rate 26 size 2.2..3.4 speed 0.5..2 radius 1.6 up 15 drag 0.6 life 1.4..2.4
 fire delay 1.3 count 30 size 3..4.4 speed 3..5 radius 2.5 up 17 drag 0.7 life 1.6..3
 sparks count 140 speed 16..46 size 0.04..0.09 life 1..2.4
 smoke delay 0.5 for 6 rate 14 size 2..2.8 speed 0.4..1.2 radius 1.4 up 9 drag 0.5 life 4..6 smoke #4a4540
 smoke delay 1.8 count 26 size 3.4..5 speed 3..5 radius 3 up 13 drag 0.6 life 6..9 smoke #57514b
 dust count 60 size 2..3 speed 16..28 radius 3 life 3..5
 debris count 40 speed 12..28 size 0.12..0.4
 embers delay 0.4 count 60 speed 3..10 radius 4 life 3..6
 light range 80 bright 20 life 2.4
 scar size 12..13 life 120
 haze size 30 life 0.9

effect dust
 dust count 3 size 0.2..0.35 speed 0.4..1 radius 0.15 life 0.8..1.6 opacity 0.4

effect wash
 dust rate 40 flat yes size 0.35..0.6 speed 4..8 radius 1 life 0.7..1.4 opacity 0.35

effect spray
 dust count 4 flat no spread 40 size 0.12..0.25 speed 1..3 gravity 5 life 0.5..0.9 smoke #dfeaf0 opacity 0.6
 sparks count 6 spread 45 speed 2..4 size 0.01..0.02 life 0.4..0.8 gravity 9.8 color #cfe2ee bright 1

effect mist
 dust count 2 flat no spread 60 size 0.5..1.1 speed 0.5..2 gravity 3 life 0.6..1.2 smoke #eef4f6 opacity 0.16
 sparks count 5 spread 50 speed 2..4 size 0.01..0.02 life 0.4..0.8 gravity 9.8 color #cfe2ee bright 1

effect splash
 dust count 12 flat no spread 18 size 0.16..0.3 speed 3..6.5 gravity 9.8 drag 0.4 life 0.8..1.2 smoke #e6f0f4 opacity 0.7
 dust count 18 flat yes size 0.2..0.35 speed 1.5..3 radius 0.3 life 0.7..1.2 smoke #e6f0f4 opacity 0.5
 sparks count 24 spread 30 speed 3..7 size 0.012..0.025 life 0.6..1.1 gravity 9.8 color #d6e8f2 bright 1

effect crackle
 flash size 0.5 bright 6 life 0.05..0.1 color #9fc4ff
 sparks count 9 spread 180 radius 0.5 speed 1..4 life 0.1..0.3 size 0.012..0.02 color #8fb8ff gravity 0
 light range 4 bright 2 color #7fa8ff life 0.12

effect build
 sparks rate 60 spread 14 speed 5..7 size 0.015..0.03 life 0.4..0.6 color #6affb0 gravity 0 drag 0.2

effect pickup
 flash size 0.9 bright 5 life 0.15 color #ffe58a
 sparks count 20 spread 180 speed 1.5..4 life 0.4..0.8 size 0.015..0.03 color #ffd75a gravity 2
 embers count 10 speed 0.4..1 radius 0.3 up 1 life 0.6..1.1 color #ffe9a0
 light range 4 bright 2 color #ffd75a life 0.3

effect teleport
 flash size 1.8 bright 9 life 0.2..0.25 color #b48cff
 shock size 0.4 grow 5 life 0.4 color #b48cff
 embers count 40 speed 0.2..0.8 radius 0.7 up 3 drag 0.6 life 0.6..1.4 color #c8a8ff
 sparks count 24 spread 12 radius 0.5 speed 4..9 life 0.3..0.7 color #d0b8ff gravity 0
 haze size 3 life 0.5
 light range 9 bright 5 color #a878ff life 0.5
