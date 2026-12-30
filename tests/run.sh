#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# -ne 1 || ! -f "$1/src/impl/dejitter.cpp" || ! -f "$1/src/impl/oneshot_event.cpp" ||
      ! -f "$1/src/impl/periodictimer.cpp" || ! -f "$1/src/impl/softwatchdog.cpp" ]]; then
  echo "Usage: $0 /path/to/GPIOUtils" >&2
  exit 2
fi
gpio="$(cd "$1" && pwd)"
cxx="${CXX:-g++}"
export LC_ALL=C
ulimit -c 0

common=(-std=c++11 -O1 -Wno-cpp -DSERIAL=0x0 -DARDUINO_ARCH_AVR
  -DNUM_DIGITAL_PINS=20 -I"$root/tests/mock" -I"$gpio/src" -I"$root/morse")
codec_common=(-std=c++11 -O1 -I"$root/morse")
if [[ "${SANITIZE:-1}" != 0 ]]; then
  common+=(-fsanitize=undefined -fno-sanitize-recover=undefined)
  codec_common+=(-fsanitize=undefined -fno-sanitize-recover=undefined)
fi

build="$root/tests/.build"
mkdir -p "$build"

# The wire codec is portable C++; build it without Arduino or RF24 mocks.
echo "=== radio protocol ==="
"$cxx" "${codec_common[@]}" "$root/tests/radio-protocol.cpp" \
  "$root/morse/RadioProtocol.cpp" -o "$build/radio-protocol"
timeout 30 "$build/radio-protocol"

for config in pwm no-pwm uno; do
  echo "=== $config ==="
  extra=()
  case "$config" in
    no-pwm) extra+=(-DMORSER24_NO_PWM);;
    uno) extra+=(-DNUM_ANALOG_INPUTS=6);;
  esac
  out="$build/$config"
  mkdir -p "$out"
  objs=()
  for src in "$root"/morse/*.cpp "$root/morse/morse.ino" \
      "$gpio/src/impl/dejitter.cpp" "$gpio/src/impl/debounce.cpp" "$gpio/src/impl/oneshot_event.cpp" \
      "$gpio/src/impl/periodictimer.cpp" "$gpio/src/impl/softwatchdog.cpp" "$root/tests/mock/mock_extra.cpp"; do
    obj="$out/$(basename "$src").o"
    "$cxx" "${common[@]}" "${extra[@]}" -x c++ -c "$src" -o "$obj"
    objs+=("$obj")
  done

  for test in startup fr05 fr07 fr10 fr13 item1 editor manual remote-manual playback serial \
      reset-repro radio-direct end-to-end; do
    "$cxx" "${common[@]}" "${extra[@]}" "$root/tests/$test.cpp" "${objs[@]}" -o "$out/$test"
    timeout 30 "$out/$test"
  done

  # Standalone component tests link only their required implementations.
  "$cxx" "${common[@]}" "${extra[@]}" "$root/tests/store.cpp" \
    "$out/Configuration.cpp.o" "$out/MessageStore.cpp.o" "$out/mock_extra.cpp.o" -o "$out/store"
  timeout 30 "$out/store"
  "$cxx" "${common[@]}" "${extra[@]}" "$root/tests/output.cpp" \
    "$out/OutputController.cpp.o" "$out/dejitter.cpp.o" "$out/oneshot_event.cpp.o" "$out/mock_extra.cpp.o" -o "$out/output"
  timeout 30 "$out/output"
  "$cxx" "${common[@]}" "${extra[@]}" "$root/tests/encoder.cpp" "$out/Encoder.cpp.o" -o "$out/encoder"
  timeout 30 "$out/encoder"

  for test in playback-trace radio-trace application-trace; do
    "$cxx" "${common[@]}" "${extra[@]}" "$root/tests/$test.cpp" "${objs[@]}" -o "$out/$test"
  done
  timeout 30 "$out/playback-trace" > "$out/playback.trace"
  timeout 30 "$out/radio-trace" > "$out/radio.trace"
  for role in master standalone slave; do
    timeout 30 "$out/application-trace" "$role" > "$out/$role.trace"
  done
done

(cd "$build" && sha256sum -c "$root/tests/expected.sha256")
echo "All host regression tests passed."
