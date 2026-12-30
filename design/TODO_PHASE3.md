# TODO_PHASE3

**Closed — all implementation/audit items resolved or given an agreed disposition.** [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) records the ten passing essential hardware tests, host regression evidence, final audit dispositions and deferred characterization. The original findings and acceptance criteria remain below for reference.

Outstanding findings from the Phase 3 final audit of `v7` (after the audit
fixes, commit `e61def9`), together with unresolved findings and verification
work carried forward from [TODO_PHASE2.md](TODO_PHASE2.md) and
[TODO_PHASE1.md](TODO_PHASE1.md). Original audit item numbers and previously
recorded severities are retained, with the originating phase identified.

These items were addressed in Phase 4 according to [IMPLEMENTATION.md](IMPLEMENTATION.md).
The chronological technical-debt resolution plan remains in
[LONG_PASTA.md](LONG_PASTA.md). Preserve the EEPROM layout, serial workflow,
fixed-at-reset jumper configuration and one-way radio operation.

## Phase 3 audit disposition

| Item | Finding | Disposition |
| --- | --- | --- |
| 1 | One-second communication-error indication | Implemented with GPIOUtils OneShotEvent in `0f056a8`; functional remote manual timeout indication verified (item 8); further characterization deferred. |
| 2 | Periodic A7 sampling and live PWM adjustment | Won't fix (unnecessary). Reverted in `1399d79`; retain sampling on each ON assertion and hold duty during a sustained ON. |
| 3 | Unnecessary idle-playback gating | Implemented in `e61def9`; host regressions passed. Functional playback/interrupt responsiveness verified; measured service latency deferred. |
| 4 | Blocking legacy message reception | Implemented in step 4.3; 239-character transfer verified physically, fault injection host-tested. |
| 5 | Single-packet RF24 write latency | Deferred characterization; functional control commands and keying passed. No software change unless measured latency justifies it. |
| 6 | Documentation reconciliation | Completed in the updates to IMPLEMENTATION.md and LONG_PASTA.md accompanying the audit fixes. |

Retain the agreed synchronous exceptions: startup indications, persistent
FAULT behavior, exclusive local message editing with output OFF and no radio
transmission until commit, rare EEPROM writes and whole-message transmission.
Do not convert an operation to non-blocking merely to eliminate delay().

## Phase 4 — Radio integration

### Phase 1 item 2 — Late legacy message terminator (High)

- [x] Resolve the ambiguous termination of legacy radio message transactions
  through the agreed BEGIN/DATA/END protocol and whole-message CRC.
- Reproduction: a partial message times out; the slave restores its previous
  committed message and pauses output. A delayed empty termination packet
  then arrives and is interpreted as a deliberate clear.
- The Phase 2 item 1 correction to duplicate terminators does not resolve
  this distinct ambiguity.
- Acceptance: ignore END when no transaction is active. On an incomplete,
  invalid or interrupted transaction, preserve the last committed RAM and
  EEPROM message and remain paused until explicit recovery. A deliberate
  empty-message transaction must still be accepted. Do not add acknowledgments
  or automatic retransmissions.
- Design: [RADIO.md](RADIO.md), message transaction and validation rules.

### Phase 3 item 4 — Blocking legacy message reception

- [x] Replace the legacy blocking receive assembly in step 4 radio integration,
  together with the new protocol; do not retrofit a temporary state machine
  for the legacy packet format.
- Reproduction: after a message fragment arrives, receiveMessage() waits in
  10 ms increments for the next packet, for up to one second per missing
  fragment. The slave's playback is intentionally stopped during reception,
  but the wait also prevents status and local key servicing.
- Acceptance: stage newly accepted fragments across normal service iterations,
  enforce an inactivity deadline using rollover-safe timing, and return
  promptly to other services while a transaction is incomplete. A local
  slave key takeover must cancel the staged transaction without committing it
  and follow the agreed reset-only exit policy. Apply the appropriate fault
  and manual-control timeout policy without waiting on a missing packet.
  Preserve committed RAM/EEPROM on failure; keep output OFF until recovery
  unless a higher-priority mode takes ownership. Commit only a complete valid
  message, with deliberate empty-message handling as specified in RADIO.md.
- Verification: exercise missing, delayed, malformed and replaced fragments,
  deadline expiry/rollover, local key takeover, status servicing and reception
  of a complete message. Host tests cover these paths; verify the new protocol
  on both physical devices.
- Design: [RADIO.md](RADIO.md), [PLAYBACK.md](PLAYBACK.md),
  [LONG_PASTA.md](LONG_PASTA.md), LP-06, LP-10 and LP-11.

## Phase 4 — Service and hardware verification close-out

### Phase 3 item 5 — Single-packet RF24 write latency

- [x] Established working radio communication and verified commands and remote keying.
- **Deferred verification:** Measure the elapsed time of
  radio.write() for a single control packet, including local TX failure on
  otherwise functioning hardware. Record its impact on the Morse waveform,
  key/control service and normal service-loop latency. Use the agreed radio
  service target as a starting point for measurements, not as a proven bound.
- Hardware auto-acknowledgments and automatic retransmissions are disabled.
  A local TX completion indicates transmission, not receipt or remote commit.
- The main concern during normal playback is the occasional follower-control
  packet, which could extend an active mark or gap. Manual commands and timing
  changes have their existing mode/timing actions; whole-message sends are rare
  and do not need to preserve the master's ongoing waveform.
- Disposition: functional communication verified; detailed latency characterization deferred. No software change proposed.
  Revisit the time-critical TX mechanism if measured latency or failure
  behavior warrants it, or if required by the integrated Phase 4 mode policy.
  Do not introduce an unverified asynchronous RF24 driver in Phase 3.
- Design: [RADIO.md](RADIO.md), radio service and proposed timing targets.

### Phase 1 item 5 / Phase 3 item 1 — Transient communication-error indication (Medium)

- [x] Implement the one-second indication using GPIOUtils OneShotEvent. Host
  regressions cover expiry, coalescing, rollover, follower restoration and
  persistent fault precedence.
- [x] Remote manual timeout/error indication and recovery verified on the actual circuits (hardware test 8).
- **Deferred verification:** characterize transient indications under other injected radio reception errors and concurrent activities.
- Acceptance: restore the current follower state after one second without
  needing another packet; repeated errors coalesce without renewing the indication. Do not
  automatically resume playback after failed reception. Persistent faults
  remain latched and take precedence over transient indications.
- Design: [OUTPUT.md](OUTPUT.md).

### Phase 2 item 2 — UART receive-buffer overflow and lost line delimiters (P2, Medium)

- [x] Address the normal-playback blocking cause in steps 3.3–3.4 and 3.6:
  cooperative playback and bounded ordinary command parsing, with best-effort
  playback-character logging. Keep the exclusive blocking message editor.
- [x] Normal editor/commands and maximum-length message verified on hardware.
- **Deferred verification:** exercise the finite AVR UART buffer on hardware at 9600 baud. Measure
  RX service latency and throughput during long marks, gaps and repetition
  pauses; test split and consecutive LF, CR and CRLF lines.
- Reproduction: if the usual 63-byte usable AVR RX buffer fills with data
  before servicing, the following delimiter may be lost. The next blank
  line can end the preceding line instead of explicitly committing it.
- Acceptance: for received bytes, retain and preview the first 63 characters
  of an overlong text line subject to remaining capacity, discard its suffix
  through the received delimiter, and warn on truncation. Preserve the
  239-byte staged-message limit and explicit blank-line commit/clear policy;
  do not execute partial or overlong commands.
- Limitation: host tests do not model AVR UART buffer loss. HardwareSerial
  does not reliably report every dropped byte, and a delimiter already lost
  cannot be reconstructed. Assess stalls caused by intentional synchronous
  operations such as EEPROM saves and console diagnostics; document remaining
  limitations rather than inventing a new framing protocol.
- Design: [SERIAL.md](SERIAL.md), [PLAYBACK.md](PLAYBACK.md).

### Phase 2 item 3 — Rejected non-follower commands interrupt playback (P2, Medium)

- [x] Remove the ordinary playback/serial coupling in steps 3.3–3.4 and 3.6,
  including the Phase 3 item 3 idle-start gate. Dispatch radio packets
  independently of playback and validate ordinary controls before cancelling
  playback. Host regressions cover partial, malformed and rejected commands,
  follower continuity and accepted interruptions.
- **Deferred verification:** measure waveform/cursor continuity on the actual master, standalone and
  slave under partial, malformed, overlong and out-of-range commands and
  invalid unrelated radio packets. Verify unchanged settings, EEPROM and
  transmitted settings, with appropriate diagnostic/status indications.
- [x] Implement the local mode-policy portion in step 4.1: pending bytes or
  rejected/settings commands do not exit transmitter local-key mode, and
  slave local-key mode ignores USB input and all radio traffic until reset.
  Host tests cover edge-triggered take-over, command priority and editor exit
  (LP-02, LP-03). User confirmed slave-key takeover, ignored incoming message
  and reset-only exit on actual hardware. Essential manual/editor/remote control and recovery checks subsequently passed.
- Acceptance: neither rejected nor incomplete ordinary control input causes
  cancellation/restart, cursor reset, a new pause, output ownership change,
  EEPROM writes or setting transmission. Preserve explicit mode-changing
  actions, accepted timing updates, the exclusive editor and failure policy
  for active radio message transactions. Do not change these semantics
  merely to eliminate rare synchronous diagnostics.
- Design: [SERIAL.md](SERIAL.md), [PLAYBACK.md](PLAYBACK.md),
  [RADIO.md](RADIO.md), [LONG_PASTA.md](LONG_PASTA.md).

### Phase 3 item 3 — Physical playback-start verification

- [x] Remove the post-editor skip flag and complete-command idle gate. The
  playback engine is serviced after ordinary console processing even when
  a command completes or is rejected; it determines whether to advance.
- [x] Functional playback following publication of a nonempty message verified on hardware.
- **Deferred verification:** instrument continuous ordinary input on actual UART hardware to measure service under sustained load. Host tests cover idle-start and continuous/rejected command handling.
- Design: [PLAYBACK.md](PLAYBACK.md), [IMPLEMENTATION.md](IMPLEMENTATION.md).

## Phase 4 — Optional improvement (not an audit defect)

- [x] FR-14 (nice to have): drive D7 HIGH during each existing successful-radio
  startup beep, then LOW. Preserve the 100 ms master pulse and the two
  100 ms slave pulses separated by 100 ms LOW. Keep the startup operation
  blocking and leave D5/D3 unchanged. Verify both roles and retain
  radio-disabled silence and FAULT behavior. Implemented in 4.5; host tests
  verify D2/D7 levels during each delay. User confirmed both master and slave startup indications; precise pulse widths and separate startup RF capture were not measured.
  See [V7.md](V7.md) and [OUTPUT.md](OUTPUT.md).

## Final verification disposition (not additional audit defects)

- [x] Near-final Nano build measured (17,094 bytes flash, 990 bytes static RAM).
- [x] Functional GPIO, startup, message playback, code-key takeover, editor,
  follower/timing commands, EEPROM persistence/bank selection, restored radio
  link, maximum-length message transfer, remote manual refresh/timeout and
  auxiliary controller tested successfully on actual circuits.
- [x] All final host regressions and reviewed trace comparisons passed.
- Deferred characterization (not marked passed): exact final AVR builds,
  stack margin, D3 inversion and adjustable PWM, waveform and RF latency,
  UART saturation and delimiter-loss, legacy EEPROM byte dumps and deliberate
  physical fault injection. See the detailed list in section 4 of
  [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md). All software audit items are closed;
  this additional work is not an open refactoring task.

The final Phase 3 firmware at `e61def9` passed all 16 assertion suites per
configuration (including 495 cooperative playback cases) and all 15 reference
trace comparisons across PWM Nano, no-PWM Nano and Uno configurations. Six
master/standalone reference hashes were updated for the reviewed idle-start
change; the nine waveform, radio and slave references remained byte-identical.
Host simulations do not substitute for AVR compilation, actual timing or
physical hardware verification.
