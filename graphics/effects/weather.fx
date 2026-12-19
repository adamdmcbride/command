# The weather that comes with the engine. A game loads its own the same way: weather.load_text("weather mine\n rain amount 0.4\n ...").
#
# A weather is a line "weather NAME" and then a line for each thing it has; what it does not have, it goes without.
#   rain       amount 0..1   speed 11 (metres a second)   color #b8c4d0
#   snow       amount 0..1   speed 1.6                    color #f0f4ff
#   wind       speed 6 (metres a second)   way 90 (degrees: 0 blows along +x, 90 along +z)   gust 0..1 (how uneven it is)
#   ground     wet 0..1   puddles 0..1   snow 0..1
#   lightning  every 4..9 (seconds)   range 30..160 (metres from what is looked at)   bright 3   color #b9ccff

weather drizzle
 rain amount 0.25 speed 8
 wind speed 2 gust 0.3
 ground wet 0.5 puddles 0.15

weather rain
 rain amount 0.65
 wind speed 5 gust 0.4
 ground wet 0.9 puddles 0.4

weather storm
 rain amount 1 speed 14
 wind speed 13 gust 0.7
 ground wet 1 puddles 0.6
 lightning every 2..6

weather snow
 snow amount 0.6
 wind speed 2 gust 0.4
 ground snow 0.7

weather blizzard
 snow amount 1 speed 2.4
 wind speed 13 gust 0.6
 ground snow 1

weather windy
 wind speed 10 gust 0.6
