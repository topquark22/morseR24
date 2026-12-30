# TODO_PHASE2

**Closed — historical audit snapshot.** See [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) for the final disposition of every item, successful physical tests and deferred verification. Unchecked boxes in this historical record describe work outstanding at the time of the audit, not active implementation TODOs.

Outstanding findings from the Phase 2 final audit of `v7` (audited commit
`b304b79`), together with the unresolved findings and verification work carried
forward from [TODO_PHASE1.md](TODO_PHASE1.md). Original audit item numbers and
severities are retained, with the originating phase identified explicitly.

Phase 2 audit items 1, 4, 5 and 6 were resolved in commits `1407f97`, `32747b0`,
`6a1b2b1` and `e5a3d97`, respectively. The duplicate radio terminator fix in
Phase 2 item 1 does not resolve the distinct late-terminator ambiguity in Phase
1 item 2.

Resolve the following issues at their indicated stages of
[the implementation plan](IMPLEMENTATION.md). The remaining structural and
behavioral technical debt is tracked separately in [LONG_PASTA.md](LONG_PASTA.md).
Do not introduce temporary architectural changes, alter the EEPROM layout or
bring forward the new radio protocol to close an audit item prematurely.

## Phase 3 — Non-blocking operation

### Phase 1 item 5 — Transient communication-error indication (Medium)

- [x] Complete the finite communication-error indication in step 3.1
  (OutputController) using a GPIOUtils one-shot. Host regression tests verify
  expiry, coalescing, rollover, follower restoration and fault precedence.
- [ ] Verify its timely service on the physical circuits during integration.
- Reproduction: after a rejected packet or failed reception, D2/D7 can remain
  asserted until another packet arrives.
- Acceptance: indicate a communication error for one second, then restore the
  current follower state without requiring another packet. Do not automatically
  resume playback after a failed reception. Persistent hardware/EEPROM faults
  remain latched and take precedence over transient indications.
- Design: [OUTPUT.md](OUTPUT.md), status indication and priority policy.

### Phase 2 item 2 — UART receive-buffer overflow and lost line delimiters (P2, Medium)

- [ ] Address blocking playback and serial servicing in steps 3.3–3.4
  (PlaybackEngine and SerialConsole); verify concurrent service in step 3.6.
- Reproduction: during a blocking operation, a user can enter a line of 63 data
  bytes followed by a delimiter. If the usual 63-byte usable AVR UART receive
  buffer is full, the delimiter may be lost. The next submitted blank line can
  then be interpreted as the delimiter ending the preceding text line rather
  than the explicit commit, with no indication that the original delimiter was
  lost. Other suffix bytes may also be lost before SerialConsole sees them.
- Acceptance: service ordinary UART input and diagnostic output cooperatively,
  without waiting for a complete line during playback. Measure hardware RX
  service latency and throughput at 9600 baud, including long marks, gaps and
  repetition pauses. Recognize LF, CR and CRLF across service boundaries, retain
  the first 63 bytes of an overlong text line (subject to remaining capacity),
  discard its received suffix through the delimiter, and warn and preview the
  retained text. Preserve the 239-byte staged-message limit and explicit
  blank-line commit/clear policy; do not execute partial or overlong commands.
- Limitation: the legacy HardwareSerial API does not reliably report every
  dropped byte. A delimiter already lost in the UART cannot be reconstructed;
  do not claim guaranteed loss detection or recovery during exceptional stalls
  such as synchronous EEPROM saves. Exercise the finite-buffer failure scenario
  on hardware and document the remaining limitation rather than inventing a
  new serial protocol.
- Design: [SERIAL.md](SERIAL.md), line framing, editor semantics, bounded
  cooperative service and UART throughput; [PLAYBACK.md](PLAYBACK.md).

### Phase 2 item 3 — Rejected non-follower commands interrupt playback (P2, Medium)

- [ ] Resolve the playback/serial coupling (LP-06) in steps 3.3–3.4; apply the
  same validated-action principle to radio service and application coordination
  in steps 3.5–3.6.
- Reproduction: while a message is playing, a pending non-follower serial
  command causes the blocking playback pass to stop at a character boundary.
  Even a command such as `^2` or `*s0`, which will subsequently be rejected,
  can cause the full repetition pause and an unnecessary restart. Non-follower
  radio packets likewise interrupt playback before their validity is known.
- Acceptance: receiving bytes, a partial command or a rejected standalone
  command or unrelated radio packet must not by itself cancel/restart playback,
  reset the cursor, alter output ownership, introduce a new repetition pause,
  change settings, write EEPROM or transmit a setting. Report the appropriate
  diagnostic without introducing a blocking wait. Preserve the agreed behavior
  for accepted mode-changing actions, timing updates, explicit message editing,
  and incomplete/invalid active radio message transactions; preserve valid
  follower-command continuity.
- Verification: inject partial, malformed, overlong and out-of-range commands
  at different playback phases, and reject invalid unrelated radio packets.
  Verify waveform/cursor continuity, unchanged settings and persistence, and
  correct diagnostic/status handling. Verify accepted interruptions separately.
- Design: [SERIAL.md](SERIAL.md), [PLAYBACK.md](PLAYBACK.md),
  [RADIO.md](RADIO.md); [LONG_PASTA.md](LONG_PASTA.md), LP-06 and LP-11.

## Phase 4 — Radio integration

### Phase 1 item 2 — Late legacy message terminator (High)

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

- [ ] Compile the Phase 2 firmware and subsequent changes for classic Nano
  (PWM and no-PWM) and Uno against the required library versions. Record flash
  and static SRAM usage and assess stack headroom. The initial Nano baseline
  was 16,476 bytes of program storage and 883 bytes of static SRAM; the reported
  PHASE1 Nano build was 13,162 bytes and 638 bytes, respectively. Earlier
  successful Nano builds do not constitute final Phase 2 verification.
- [ ] Complete the physical GPIO/PWM (including inverted output and follower),
  key and waveform timing checks. D2/D5 and several intermediate Phase 2
  changes have been tested on hardware; full PWM and inverted-output
  verification remains outstanding.
- [ ] Verify EEPROM compatibility, settings and message persistence across all
  four banks, including reset/upgrade, full-area legacy messages and incomplete
  serial/radio edits.
- [ ] Exercise serial timing, framing, truncation and commit/clear behavior under
  real UART load, including the remaining delimiter-loss finding above.
- [ ] Establish and verify working one-way radio communication on the existing
  circuits, then test the Phase 2 master/slave transport, message synchronization,
  receive rollback, control packets, follower continuity and fault diagnostics.
  Radio communication reportedly stopped working on the old firmware months
  before Phase 2; investigate that problem separately rather than attributing
  it to this refactor. Physical radio verification of steps 2.8–2.9 remains
  outstanding.
- [ ] Run the checked-in [host regression harness](../tests/README.md) after
  each subsequent implementation step; update assertions and reference trace
  digests only for reviewed, intentionally changed behavior.

The final Phase 2 host regression run passed all 16 assertion suites and 15
trace comparisons across PWM Nano, no-PWM Nano and Uno configurations.
Host simulations do not substitute for AVR compilation or physical testing.
