#!/usr/bin/env bash
set -euo pipefail

country=$1
serial=emulator-5554
evidence="device/$country"
mkdir -p "$evidence"
diagnose() {
    if [[ $? != 0 ]]; then
        timeout 20 adb -s "$serial" exec-out screencap -p > "$evidence/failure.png" || true
        timeout 10 adb -s "$serial" logcat -d -s EW4Rebuild EW4Presentation AndroidRuntime > "$evidence/game.log" || true
        timeout 5 adb -s "$serial" logcat -d -b crash > "$evidence/crash.log" || true
    fi
}
trap diagnose EXIT

play() {
    python3 tests/android_delivery_opening.py "$serial" delivery/ew4-independent-dev.apk "$evidence" "$@"
}
compare_saves() {
    build/ew4-playthrough compare-world-saves qualification "$evidence/$1.ew4save" "$evidence/$2.ew4save"
}
compare_command() {
    local before=$1 after=$2
    shift 2
    build/ew4-playthrough compare-world-command qualification "$evidence/$before.ew4save" "$evidence/$after.ew4save" "$@"
}
case "$country" in
    finale)
        build/world-final-turn-fixture qualification "$evidence"
        play --final-turn
        compare_saves expected-result displayed-result
        compare_saves expected-result restored-result
        cp "$evidence/conquest-result.png" delivery/
        ;;
    britain)
        if [[ -s previous/ew4-independent-dev.apk ]]; then
            python3 tests/android_delivery_opening.py "$serial" previous/ew4-independent-dev.apk "$evidence" --expect-motion --upgrade-to delivery/ew4-independent-dev.apk
            cp "$evidence/upgrade.json" delivery/
        else
            play --expect-motion
        fi
        compare_saves saved loaded
        compare_command sail-before sail-after move 13686 13685
        cp "$evidence"/{opening.png,resumed.png,fleet-frames.txt,fleet-memory.txt} delivery/
        ;;
    france)
        play --france --supply --field-report --expect-motion --arrival
        compare_saves shipment-before shipment-resumed
        compare_saves shipment-delivered shipment-delivered-loaded
        compare_command shot-before shot-after attack 6797 6799
        cp "$evidence"/*-frames.txt "$evidence"/*-memory.txt "$evidence"/{artillery-log.txt,field-battery-equipped.png,player-turns.json} delivery/
        ;;
    cavalry)
        play --cavalry
        compare_command recruit-before recruit-after card 5055 17
        compare_saves recruit-saved recruit-loaded
        python3 tests/android_delivery_opening.py --compare-muster "$evidence/british-horse-muster.rgb" "$evidence/british-heavy-horse-muster.rgb"
        cp "$evidence"/british-*.png delivery/
        ;;
    qing)
        play --development
        compare_command reform-before reform-after reform 19410 2
        compare_saves reform-saved reform-loaded
        compare_command move-before move-after move 19410 19628
        compare_command attack-before attack-after attack 19628 19844
        cp "$evidence"/{qing-development.png,qing-muster.png,qing-muster.json,qing-move.mp4,qing-attack.mp4} delivery/
        ;;
    haiti)
        play --haiti
        compare_command recruit-before recruit-after card 20992 0
        compare_saves recruit-saved recruit-loaded
        cp "$evidence"/{haiti-militia.png,haiti-muster.png,haiti-muster.json} delivery/
        ;;
    *) echo "Unknown player journey: $country" >&2; exit 2 ;;
esac
