#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir "$t/bin" "$t/music"
cc -Wall -Wextra -Werror -DSD_BIN="\"$t/bin/\"" -DSD_MUSIC="\"$t/music/\"" signaldeck.c -o "$t/signaldeck"
export LOG="$t/log"
printf 'q\n' | "$t/signaldeck" >"$t/base"
! grep -q 'Browse online\|bundled songs' "$t/base"
cat >"$t/bin/sdmodland" <<'E'
#!/bin/sh
echo "online:$*" >>"$LOG"
E
cat >"$t/bin/decklocal" <<'E'
#!/bin/sh
printf '%s|%s\n' "$1" "$2" >>"$LOG"
E
chmod +x "$t/bin/"*
printf 'callme\tCall Me\tBlondie\tCALLME.VGM\t\n' >"$t/music/local.tsv"
printf 'sweetpsg2\tTemporary mix\tArtist\tCALLME.VGM\t\n' >>"$t/music/local.tsv"
printf 'ghostscore\tAbsent\tArtist\tABSENT.VGM\t\n' >>"$t/music/local.tsv"
touch "$t/music/CALLME.VGM"
printf 'b\nf\nBlondie\ncallme\nl\n\nq\n' | "$t/signaldeck" >"$t/menu"
grep -q 'Browse online' "$t/menu"
grep -q 'Call Me (Blondie)' "$t/menu"
! grep -Ei 'sweetmix|sweetpsg|ghostscore|elksvgm|decklocal|sdmodland' "$t/menu"
(cd "$t"; touch track001.vgm; ./signaldeck play track001.vgm)
printf 'online:\nplay|callme\nonline:--play track001.vgm\n' >"$t/want"
cmp "$t/want" "$LOG"
echo 'SignalDeck front-door tests PASS'
