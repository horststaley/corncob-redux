#!/usr/bin/env bash
# Checks that V3 Studio can show loop/Containerfile whole on the card that asks the owner about it, which its setup must do
# or refuse the file. The rule is fencedAsWritten's, in loop/workflows/lib/projectCard.ts of horststaley/v3studio.
set -euo pipefail
export LC_ALL=C
cd "$(dirname "$0")/.."

file=loop/Containerfile
most=16000
why="V3 Studio's setup can't show such a file on the owner's card, and refuses it"
wrong=0
# PATTERN WHAT
refuse() {
  local line lines
  # 1 is no such line; anything above, a grep that couldn't look.
  lines=$(grep -naP -- "$1" "$file" | cut -d: -f1) || (($? == 1))
  for line in $lines; do
    echo "::error file=$file,line=$line::$file, line $line, has $2: $why. Reword it, or put it in a script beside the file." >&2
    wrong=1
  done
}
refuse '`' 'a backtick'
refuse '\*\*' 'two asterisks together'
refuse '__' 'two underscores together'
refuse '[^\t\x20-\x7e]' "a character that isn't printable ASCII or a tab"
size=$(wc -c < "$file")
if ((size > most)); then
  echo "::error file=$file::$file has $size characters, more than $most: $why. Put some of it in a script beside the file." >&2
  wrong=1
fi
if ((wrong == 0)); then
  echo "V3 Studio's card can show $file: $size characters of at most $most"
fi
exit "$wrong"
