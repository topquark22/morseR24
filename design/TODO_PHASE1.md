# TODO_PHASE1

**Closed — historical audit snapshot.** See [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) for the final disposition of every item, successful physical tests and deferred verification. Unchecked boxes in this historical record describe work outstanding at the time of the audit, not active implementation TODOs.

Outstanding findings from the Phase 1 final audit of `v7` (audited commit `9df792f`).
Original audit item numbers and severities are retained. Items 1, 6 and 7 were
resolved in subsequent commits `4eb22f3` and `76c1704`.

These issues are deferred to the indicated stages of [the implementation plan](IMPLEMENTATION.md);
do not introduce temporary architectural or protocol changes to resolve them.

## Phase 2 — Class extraction

### Item 3 — Serial line framing (Medium)

- [x] Replaced the legacy burst-based serial reader in step 2.7 (`SerialConsole`), using blocking delimiter-based collection.
- Reproduction: supplying `*s1\n0\n` in a single RX burst can be interpreted as
  the timing command `*s10` and apply a 10 ms dot duration.
- Acceptance: recognize explicit LF, CR and CRLF boundaries; collect complete
  lines across input bursts; do not concatenate distinct lines, execute partial
  commands or interpret an overlong line's suffix as a new command. Retain the
  checked numeric and timing validation introduced in Phase 1.
- Design: [SERIAL.md](SERIAL.md), sections 3 and 4.

### Item 4 — Invalid new serial message representations (Medium)

- [x] Validated message representation and preserved committed data in steps 2.2
  (`MessageStore`) and 2.7 (`SerialConsole`).
- Reproduction: a new message starting with byte `0xFF` can be saved; the next
  startup interprets the selected EEPROM bank as unused and initializes it.
  An embedded NUL can be saved, causing the loaded message to be truncated.
- Acceptance: reject embedded NUL and a leading `0xFF` in new messages before
  committing or transmitting them; retain the previous committed message and
  restart text entry on error. Preserve valid legacy EEPROM records, including
  240-byte full-area messages. Continue accepting unsupported but representable
  text bytes for playback diagnostics.
- Design: [SERIAL.md](SERIAL.md), sections 3 and 5;
  [V7.md](V7.md), EEPROM compatibility requirements.

## Phase 3 — Non-blocking operation

### Item 5 — Transient communication-error indication (Medium)

- [ ] Complete the finite communication-error indication in step 3.1
  (`OutputController`); step 2.3 extracts the existing follower and status arbitration.
- After a rejected packet or failed reception, the current error indication on
  D2/D7 can remain asserted until another packet arrives.
- Acceptance: indicate a communication error for one second, then restore the
  current follower state without requiring another packet. Do not automatically
  resume playback after a failed reception. Persistent hardware/EEPROM faults
  remain latched and take precedence over transient indications.
- Design: [OUTPUT.md](OUTPUT.md), status indication and priority policy.

## Phase 4 — Radio integration

### Item 2 — Late legacy message terminator (High)

- [ ] Resolve the ambiguous termination of legacy radio message transactions
  through the agreed BEGIN/DATA/END protocol and whole-message CRC.
- Reproduction: a partial message times out; the slave restores its previous
  committed message and pauses output. A delayed empty termination packet
  then arrives and is interpreted as a deliberate clear.
- Acceptance: ignore END when no transaction is active. On an incomplete,
  invalid or interrupted transaction, preserve the last committed RAM and
  EEPROM message and remain paused until explicit recovery. A deliberate
  empty-message transaction must still be accepted. Do not add acknowledgments
  or automatic retransmissions.
- Design: [RADIO.md](RADIO.md), message transaction and validation rules.

## Outstanding verification (not additional audit defects)

- [ ] Compile the Phase 1 firmware for classic Nano (PWM and no-PWM) and Uno
  against the required library versions; record flash and static SRAM usage.
  The recorded baseline was 16,476 bytes of program storage and 883 bytes
  of static SRAM on the Nano.
- [ ] Complete physical GPIO/PWM and waveform timing checks, EEPROM compatibility
  checks across all four banks, and one-way radio tests on the actual devices.

Host regression tests passed, but they do not substitute for AVR compilation
or hardware verification.
