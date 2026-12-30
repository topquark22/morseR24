# TODO_PHASE3

Outstanding findings from the Phase 3 final audit of `v7` (after the audit
fixes, commit `e61def9`), together with unresolved findings and verification
work carried forward from [TODO_PHASE2.md](TODO_PHASE2.md) and
[TODO_PHASE1.md](TODO_PHASE1.md). Original audit item numbers and previously
recorded severities are retained, with the originating phase identified.

Resolve these items in Phase 4 according to [IMPLEMENTATION.md](IMPLEMENTATION.md).
The chronological technical-debt resolution plan remains in
[LONG_PASTA.md](LONG_PASTA.md). Preserve the EEPROM layout, serial workflow,
fixed-at-reset jumper configuration and one-way radio operation.

## Phase 3 audit disposition

| Item | Finding | Disposition |
| --- | --- | --- |
| 1 | One-second communication-error indication | Implemented with GPIOUtils OneShotEvent in `0f056a8`; physical verification pending (Phase 1 item 5 below). |
| 2 | Periodic A7 sampling and live PWM adjustment | Won't fix (unnecessary). Reverted in `1399d79`; retain sampling on each ON assertion and hold duty during a sustained ON. |
| 3 | Unnecessary idle-playback gating | Implemented in `e61def9`; host regressions passed. Physical service-latency verification pending. |
| 4 | Blocking legacy message reception | Implemented in step 4.3; physical verification pending. |
| 5 | Single-packet RF24 write latency | Hardware verification pending; no software change proposed unless measurements justify it. |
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

## Phase 4 — Outstanding service and hardware verification

### Phase 3 item 5 — Single-packet RF24 write latency

- [ ] Establish working radio communication, then measure the elapsed time of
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
- Disposition: hardware verification pending, no software change proposed now.
  Revisit the time-critical TX mechanism if measured latency or failure
  behavior warrants it, or if required by the integrated Phase 4 mode policy.
  Do not introduce an unverified asynchronous RF24 driver in Phase 3.
- Design: [RADIO.md](RADIO.md), radio service and proposed timing targets.

### Phase 1 item 5 / Phase 3 item 1 — Transient communication-error indication (Medium)

- [x] Implement the one-second indication using GPIOUtils OneShotEvent. Host
  regressions cover expiry, coalescing, rollover, follower restoration and
  persistent fault precedence.
- [ ] Verify timely service on the actual circuits, including during radio
  reception and normal concurrent activities.
- Acceptance: restore the current follower state after one second without
  needing another packet; repeated errors coalesce without renewing the indication. Do not
  automatically resume playback after failed reception. Persistent faults
  remain latched and take precedence over transient indications.
- Design: [OUTPUT.md](OUTPUT.md).

### Phase 2 item 2 — UART receive-buffer overflow and lost line delimiters (P2, Medium)

- [x] Address the normal-playback blocking cause in steps 3.3–3.4 and 3.6:
  cooperative playback and bounded ordinary command parsing, with best-effort
  playback-character logging. Keep the exclusive blocking message editor.
- [ ] Exercise the finite AVR UART buffer on hardware at 9600 baud. Measure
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
- [ ] Verify waveform/cursor continuity on the actual master, standalone and
  slave under partial, malformed, overlong and out-of-range commands and
  invalid unrelated radio packets. Verify unchanged settings, EEPROM and
  transmitted settings, with appropriate diagnostic/status indications.
- [x] Implement the local mode-policy portion in step 4.1: pending bytes or
  rejected/settings commands do not exit transmitter local-key mode, and
  slave local-key mode ignores USB input and all radio traffic until reset.
  Host tests cover edge-triggered take-over, command priority and editor exit
  (LP-02, LP-03). User confirmed slave-key takeover, ignored incoming message
  and reset-only exit on actual hardware. Other physical mode checks remain.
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
- [ ] Confirm on hardware that playback starts after publication of a
  nonempty committed message without waiting for an idle console iteration,
  and that continuous ordinary input does not starve playback or reset its
  cursor. An empty message stays idle; manual output, fault inhibition and
  explicit pause/resume behavior are unchanged.
- Design: [PLAYBACK.md](PLAYBACK.md), [IMPLEMENTATION.md](IMPLEMENTATION.md).

## Phase 4 — Optional improvement (not an audit defect)

- [x] FR-14 (nice to have): drive D7 HIGH during each existing successful-radio
  startup beep, then LOW. Preserve the 100 ms master pulse and the two
  100 ms slave pulses separated by 100 ms LOW. Keep the startup operation
  blocking and leave D5/D3 unchanged. Verify both roles and retain
  radio-disabled silence and FAULT behavior. Implemented in 4.5; host tests
  verify D2/D7 levels during each delay. User confirmed the slave startup beeps; remaining physical verification is pending.
  See [V7.md](V7.md) and [OUTPUT.md](OUTPUT.md).

## Outstanding verification (not additional audit defects)

- [ ] Compile the Phase 3 firmware and subsequent changes for classic Nano
  (PWM and no-PWM) and Uno against the required library versions, including
  GPIOUtils 2.4.4. Record flash and static SRAM usage and assess stack
  headroom. The initial Nano baseline was 16,476 bytes of program storage
  and 883 bytes of static SRAM; the reported PHASE1 Nano build was 13,162
  bytes and 638 bytes, respectively. Earlier intermediate builds do not
  substitute for final target verification.
- [ ] Complete physical GPIO/PWM checks (including inverted output and
  follower), manual key debounce/timing, Morse and alternate-mode waveforms,
  interruption latency and status/rollover behavior. D2/D5 and several
  intermediate Phase 2 changes were tested on hardware; full PWM and
  inverted-output verification remains outstanding. Verify on-demand PWM
  adjustment at the next ON assertion; continuous live sampling is not a
  requirement.
- [ ] Verify EEPROM compatibility, settings and message persistence across all
  four banks, including physical reset/upgrade, full-area legacy messages,
  and incomplete serial/radio edits. Verify no unintended writes or migration.
- [ ] Exercise serial framing, truncation, commit/clear and ordinary commands
  under real UART load, including the remaining delimiter-loss scenario.
- [x] Restore radio connectivity on the existing circuits (user reported
  success after correcting the A5 jumper in separate link diagnostics).
- [ ] Test master/slave transport, synchronization, receive rollback, control
  packets, follower continuity and fault diagnostics on the restored link.
  User reports working v7 radio communication after 4.3; full physical
  boundary/loss/recovery and timing verification remains outstanding.
- [x] Implement remote manual refresh and timeout in step 4.4; host tests
  exercise loss, deadline/rollover, editor silence and mode priority.
- [ ] Verify the agreed Phase 4 mode policy, remote manual-control refresh
  and one-minute timeout, radio/control service latency, auxiliary controller
  (FR-12) and existing USB workflow as specified in the implementation plan.
  Close the remaining technical-debt items in LONG_PASTA.md only after
  their applicable verification.
- [ ] Run the checked-in [host regression harness](../tests/README.md) after
  each subsequent implementation step; update assertions and reference trace
  digests only for reviewed, intentionally changed behavior.

The final Phase 3 firmware at `e61def9` passed all 16 assertion suites per
configuration (including 495 cooperative playback cases) and all 15 reference
trace comparisons across PWM Nano, no-PWM Nano and Uno configurations. Six
master/standalone reference hashes were updated for the reviewed idle-start
change; the nine waveform, radio and slave references remained byte-identical.
Host simulations do not substitute for AVR compilation, actual timing or
physical hardware verification.
