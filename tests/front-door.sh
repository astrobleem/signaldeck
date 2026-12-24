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
(cd "$t"; touch track001.vgm arena.mid; ./signaldeck play track001.vgm; ./signaldeck play arena.mid)
printf 'online:\nplay|callme\nonline:--play track001.vgm\nonline:--play arena.mid\n' >"$t/want"
cmp "$t/want" "$LOG"
"$t/signaldeck" --help >"$t/help"
grep -Fq 'Usage: signaldeck' "$t/help"
grep -Fq 'SignalDeck selects its installed playback helpers for you.' "$t/help"

# The already-published EPT recipe must keep dispatching to its old
# helper names, and the new profile must work without those helpers.
for profile in EPT_83 EPT_NAMES; do
    case "$profile" in
        EPT_83) browser=sdmland ;;
        EPT_NAMES) browser=modbrows ;;
    esac
    mkdir "$t/$profile"
    cc -Wall -Wextra -Werror -D"SD_$profile" \
        -DSD_BIN="\"$t/$profile/\"" -DSD_MUSIC="\"$t/music/\"" \
        signaldeck.c -o "$t/sigdeck"
    cp "$t/bin/sdmodland" "$t/$profile/$browser"
    chmod +x "$t/$profile/$browser"
    "$t/sigdeck" --help >"$t/help"
    grep -Fq 'Usage: sigdeck' "$t/help"
    : >"$LOG"
    printf 'b\nq\n' | "$t/sigdeck" >"$t/menu"
    grep -q 'Browse online' "$t/menu"
    (cd "$t"; ./sigdeck play track001.vgm; ./sigdeck play arena.mid)
    printf 'online:\nonline:--play track001.vgm\nonline:--play arena.mid\n' >"$t/want"
    cmp "$t/want" "$LOG"
done
cc -Wall -Wextra -Werror tests/pick-name.c -o "$t/pick-name"
"$t/pick-name"
echo 'SignalDeck front-door tests PASS (manual, legacy and descriptive names)'
