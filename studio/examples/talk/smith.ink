// A smith who sells one sword, and a quest to earn it.
VAR coins = 0
VAR sword = false
VAR rats = -1

-> smith

=== smith ===
{sword: Looking after that sword?|{rats > 0: The rats are still in my cellar.|{rats == 0: No more squeaking! You did it.|Mind the sparks. What do you need?}}}
* {rats == 0} [I did the rats.] Five coins, as agreed. #coins
  ~ coins += 5
  ~ rats = -1
  -> smith
+ {coins >= 5 and not sword} [The sword, please. (5 coins)] Here. Mind the edge. #sword
  ~ coins -= 5
  ~ sword = true
  -> smith
* [Have you any work?] Rats, in the cellar. Three of them.
  ~ rats = 3
  -> END
+ [Nothing.] -> END
