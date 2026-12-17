#!/bin/sh
# Regression check for the animations: hashes 60 s of each animation's frame
# stream (fixed seed and time) and compares them with sim/golden.txt.
#   sim/golden.sh           compare (exit 1 on a difference)
#   sim/golden.sh --update  write new hashes after an intended change
set -e
cd "$(dirname "$0")"
make -s -C host
out=$(for a in rain tetris snake life maze cube lava breakout pong cave_flyer invaders game_2048; do
  printf '%s %s\n' "$a" "$(build/animsim --seed 1 --time 12:34 --scene "$a:60" | sha256sum | cut -c1-16)"
done)
if [ "$1" = "--update" ]; then
  printf '%s\n' "$out" > golden.txt
  printf '%s\n' "$out"
  exit 0
fi
printf '%s\n' "$out" | diff -u golden.txt - && echo "golden: all animations unchanged"
