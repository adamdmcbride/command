#!/bin/bash
# Until Command loads a part from here, there are two copies of it: tells when Command's has changed since (parts/sources.txt).
cd "$(dirname "$0")/.." || exit 1
MAIN=${COMMAND_MAIN:-main}
git rev-parse -q --verify "$MAIN" >/dev/null || { echo "no $MAIN here to look at" >&2; exit 1; }
BAD=0
while read -r PART FROM WAS; do
  [[ -z $PART || $PART == \#* ]] && continue
  [[ -f parts/$PART.gd || -f $PART ]] || { echo "parts/$PART.gd is gone"; BAD=1; }
  NOW=$(git rev-parse -q --verify "$MAIN:$FROM") || { echo "$FROM is gone from $MAIN: does Command load $PART now? Then take its line out"; BAD=1; continue; }
  [[ $NOW == "$WAS"* ]] || { echo "$FROM has changed on $MAIN: bring what changed into $PART, and its hash is ${NOW:0:12}"; BAD=1; }
done < parts/sources.txt
exit $BAD
