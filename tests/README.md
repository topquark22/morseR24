# Host regression tests

The regression tests run the actual sketch and component
implementations on a host computer, using simulated Arduino, EEPROM and RF24
interfaces. They do not require an Arduino board, radio, or Arduino IDE.

## Running the tests

Requirements:

- A POSIX environment (Linux, WSL, or Cygwin), Bash, and a C++11-capable
  GCC (g++) compiler.
- GNU coreutils (`timeout` and `sha256sum`).
- A local copy of [GPIOUtils](https://github.com/topquark22/GPIOUtils),
  version 2.4.4 (the version used to establish these regression baselines).

From the repository root, run:

```bash
bash tests/run.sh /path/to/GPIOUtils
```

Supply the GPIOUtils library directory containing `src/`, not the `src/`
directory itself. The script accepts paths containing spaces and can also be
run from another working directory. It does not download dependencies.

The script defaults to g++ with undefined-behaviour sanitization enabled.
If that sanitizer is unavailable on your host, run:

```bash
SANITIZE=0 bash tests/run.sh /path/to/GPIOUtils
```

Set `CXX` to select a different compatible compiler. The script builds and
runs all tests in these three configurations, stopping on any assertion,
timeout, compilation failure, sanitizer failure, or trace mismatch:

| Configuration | Simulated board/build |
| --- | --- |
| pwm | Nano, PWM enabled |
| no-pwm | Nano, PWM explicitly disabled |
| uno | Uno (six analog inputs), PWM unavailable |

The portable radio-protocol suite runs once, without Arduino or RF24 mocks,
before the three board configurations. It exercises the same table-free CRC
implementation that the target firmware will use.

All generated executables, objects and traces are stored under
`tests/.build/` (ignored by Git).

Playback tests advance a simulated millisecond clock and observe the actual output levels, rather than treating calls to `delay()` as a waveform. The trace keeps invalid-character LED timing separate from the primary signal. Ordinary playback must not call `delay()`; synchronous startup, message-transfer and EEPROM operations retain their existing exception.

## Coverage

| Test | Coverage |
| --- | --- |
| startup | All 256 startup configurations, all message banks, fixed-at-reset jumper configuration, D7 startup pulses and startup-held key intent |
| store | EEPROM layout, bounded reads, initialization, settings and staging/rollback |
| fr05 | Independent timing validation, overflow and 32-bit phase bounds |
| fr07, output | GPIO polarity, PWM/ADC, secondary output, FR-14 startup pulses and fault/status behaviour |
| fr10 | Startup faults, diagnostics, rollover, EEPROM preservation and radio error handling |
| fr13, encoder | Morse and alternate encoding modes, byte classification, spacing and bounded encoding |
| item1 | Phase 1 audit regression: editor, clear, persistence, radio and local manual output |
| editor, serial, reset-repro | Command framing, line/message limits, truncation, blank-line commit/clear, follower commands and reset during entry |
| manual | Cooperative debounced key handling, manual control and interruption, held-key/command priority, settings in key mode, editor ownership and reset-only slave key mode |
| remote-manual | GPIOUtils manual refresh and remote watchdog, missed SET/OFF, timeout boundaries and rollover, editor/resume, RF faults and local key priority |
| playback | Simulated-clock playback, cancellation, repeat/resume, rollover, concurrent serial/radio commands, idle-playback startup under continuous input, follower continuity and diagnostic backpressure |
| radio-protocol | Isolated v7 codec: eight golden frame types, 241 lengths, fragment indices, CRC, padding, control fields, buffer guards and generated frames |
| radio-direct | Typed controls, one-frame service, all message lengths, malformed/duplicate fragments, inactivity rollover and deadline crossing during RF24 service, cancellation and role guards |
| end-to-end | All 241 stored message lengths (0–240 bytes), indexed fragments and matching BEGIN/END, atomic reception and stable EEPROM on subsequent playback; independent settings with mismatched master/slave timings |
| playback-trace | 3,753 deterministic playback traces |
| radio-trace | 35,361 deterministic radio transmission traces, including fragment failures and control packets |
| application-trace | Complete master, standalone and slave interaction traces |

The trace tests compare SHA-256 digests against `expected.sha256` rather
than storing several megabytes of trace files. The playback/application
references originate from the verified Phase 2 refactor and include the
reviewed Phase 3 cooperative playback, status and idle-start changes, and the
Phase 4.1 key-debouncer initialization and explicit playback ownership changes;
the Phase 4.3 radio/application references incorporate the reviewed v7 wire
format, 10 ms inter-frame waits, and cooperative receiver; playback and
standalone traces are unchanged from 4.2. Phase 4.5 updates only master and
slave setup records for the deliberate D7 startup writes.
The runner never changes the expected digests. If a trace fails, inspect
the actual file in `tests/.build/<configuration>/` and compare it with a
run of the known-good revision. Update the expected digests only after
reviewing and approving the intended behavioural changes.

Some tests deliberately characterize the existing blocking behaviour and
known deferred technical debt (see [LONG_PASTA.md](../design/LONG_PASTA.md)).
When intentionally changing that behaviour in later phases, revise the
affected assertions/traces along with the implementation, not merely to
make a failing test pass.

## Limitations

These are host-side regression tests, not an AVR simulator. The mocks
record delays and I/O rather than exercising real timing, electrical
levels, interrupts, serial receive-buffer loss, RF propagation, or actual
EEPROM writes. Host object sizes and integer/pointer widths may differ
from AVR. An Arduino build and tests on the actual hardware are still
required.
