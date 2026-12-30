# morseR24 7.0.0 — Verification results and audit close-out

Firmware under review: `v7` at `397556d` (including the final remote
manual-control console diagnostic change). This record consolidates the
user's actual hardware test reports and the host regression results before
release. Exact firmware revision and instrument readings for each individual
physical test were not separately supplied. It does not create a release, merge branches or change firmware.

All ten essential functional hardware checks were reported successful.
All implementation/audit items from Phases 1–4 are resolved or have an agreed
Won't fix disposition. More extensive physical characterization is recorded
separately in section 4; it is not evidence of a failed functional test and
is not a condition of closing the v7 refactoring. No unperformed test is
marked as passed.

## 1. Essential hardware tests

Hardware: existing classic Nano / integrated nRF24L01 master and slave
circuits, the physical code key and serial monitor, and the actual auxiliary
controller circuit. Existing wiring and EEPROM layout retained. The
auxiliary circuit required additional soldering for the test.

These are the numbered tests agreed during Step 4.7. The results are
user-reported functional observations; no instrumented measurements or EEPROM
dumps were supplied.

| Item | Test | Result | Evidence / scope |
| --- | --- | --- | --- |
| 1 | Master/slave startup indication | PASS | Single beep and double beep work. User did not require a separate startup forwarding test. No independent RF capture or pulse-width measurement reported. |
| 2 | Follower, dot duration and pause settings (`>0`, `>1`, `*s300`, `*p1000`) | PASS | User confirmed operation, including the console diagnostics. Previous reported issue with the relative S/P restriction was corrected; the settings are independent. |
| 3 | Maximum-length message transfer (239 characters) | PASS | User reported 239-character messages work perfectly. Ordinary persistence is covered by item 9; no separate byte dump for the maximum-length record supplied. |
| 4 | Exclusive local editor | PASS | Master output stops while entering replacement text; slave playback continues independently until commit. |
| 5 | Responsiveness during a long mark | PASS | Set S to approximately 10,000 ms and issue `^0` during the mark; output turns off promptly instead of waiting for completion. No measured latency or claim about every waveform phase. |
| 6 | Slave local-key lockout | PASS | Incoming replacement message ignored in local manual mode, as expected. Earlier hardware test confirmed reset-only exit; host tests cover all packet types and USB commands. |
| 7 | Remote manual control | PASS | User reported operation works perfectly. Explicit ON/OFF commands and master keying tested functionally. |
| 8 | Remote refresh, timeout and recovery | PASS | User confirmed the complete described procedure: sustain ON beyond 70 s with the master powered; disconnect master power only; after about 60 s the slave goes OFF, indicates the error for one second and remains paused. Power the master back on; explicit ON/OFF and message-only synchronization recover without resetting the slave. |
| 9 | EEPROM persistence and bank selection | PASS | User reported this test was fine. Functional persistence and independent bank selection accepted; detailed byte-for-byte upgrade and full-area legacy verification remain host-tested rather than independently measured on hardware. |
| 10 | Auxiliary controller (FR-12) | PASS | User tested the actual auxiliary circuit after soldering. The existing reset/code-key control works. Radio forwarding from a separate third device was not separately reported. |

### Earlier physical observations

- Phase 2 Configuration and MessageStore changes were tested live. The user
  reported the hardware worked following both extractions.
- OutputController: D2 and D5 looked correct on the existing circuit. The
  board was not set up to test D3 inversion or adjustable A7/D5 PWM.
- Encoder extraction worked on physical hardware. The editor's boundary,
  truncation, blank-line clear and follower-command playback-continuity
  issues were exercised during development and the user confirmed the
  corrected interactive behavior.
- The old RF connectivity failure was diagnosed separately; successful
  communication was restored, with the A5 jumper correction and radio power
  settings discussed in the separate hardware investigation. The user
  confirmed the new v7 radio protocol worked after step 4.3, and message
  transmission and remote manual control worked in subsequent testing.
- Intermittent packet losses were also observed on working radios. Delivery
  is intentionally not guaranteed by the one-way protocol; missed commands
  can be resent by the operator. The separately tested remote manual
  failsafe does not depend on delivery of an OFF packet.

## 2. Target build measurements

Arduino IDE results supplied by the user (bytes). The classic Nano limit
used in these reports is 30,720 bytes flash and 2,048 bytes SRAM.

| Build | Program storage | Static RAM | RAM remaining |
| --- | ---: | ---: | ---: |
| Original baseline | 16,476 (53%) | 883 (43%) | 1,165 |
| PHASE1 | 13,162 (42%) | 638 (31%) | 1,410 |
| Phase 2.2 MessageStore | 13,948 (45%) | 871 (42%) | 1,177 |
| Phase 2.4 Encoder | 13,178 (42%) | 870 (42%) | 1,178 |
| Near-final v7 | 17,094 (55%) | 990 (48%) | 1,058 |

The near-final measurement was provided before commit `397556d` (the last
manual-control diagnostic change), so it is not claimed as the exact
post-change release build. The compiler/library versions and a separate
Nano no-PWM or Uno AVR build were not supplied with this measurement. Free
static SRAM is not a measured worst-case stack margin.

## 3. Host regression results

The final firmware passed the checked-in C++ host tests with undefined
behavior sanitization in all three configurations (PWM Nano, no-PWM Nano,
and Uno). These are simulated board configurations, not three physical AVR
builds. The portable radio codec tests also passed.

Selected final counts (per board configuration, except the portable codec):
256 jumper/startup configurations; 34 remote manual/timeout cases; 543
cooperative playback cases; 4,852 serial framing/editor cases; 287 direct
transport cases; all 241 supported radio message lengths; 964 storage
bank/length cases. All 15 reference trace comparisons passed after checking
and updating the three slave trace hashes for the intended manual-control
diagnostics. The other trace fields, including GPIO, packet, timing and
EEPROM behavior, were unchanged by the final diagnostic change.

### Final audit dispositions

| Origin | Item(s) | Final disposition |
| --- | --- | --- |
| Phase 1 | 1, 6, 7 | Closed: corrected by the Phase 1 audit follow-up commits. |
| Phase 1 | 2 | Closed: explicit BEGIN/DATA/END and whole-message CRC, late-frame deadline checks and host receive rollback/clear regressions. Successful physical transfer in item 3; additional controlled fault injection deferred. |
| Phase 1 | 3, 4 | Closed: explicit line delimiters, bounded editor, validation of new message representations and legacy-compatible storage. Host boundary/invalid-input cases pass; functional editor and capacity confirmed. |
| Phase 1 | 5 | Closed: OneShotEvent indication expires independently of subsequent packets; remote manual timeout/error indication observed in item 8. Host tests cover coalescing, follower restoration and precedence; detailed physical characterization deferred. |
| Phase 2 | 1, 4, 5, 6 | Closed: duplicate terminator correction, test harness and documentation fixes; legacy transport replaced in Phase 4. |
| Phase 2 | 2 | Closed for the refactor: non-blocking playback/ordinary commands, bounded editor and diagnostic handling. 239-character entry and normal commands work. Finite HardwareSerial RX-buffer limitation remains documented; arbitrary flood/stall tolerance is not claimed. |
| Phase 2 | 3 | Closed: validated commands and unrelated invalid packets do not cancel playback. Host tests cover malformed/partial input and cursor continuity; valid prompt interruption and key lockout verified physically. |
| Phase 3 | 1 | Closed: one-second timed indication (same as Phase 1 item 5). |
| Phase 3 | 2 | Won't fix: periodic live PWM sampling unnecessary; sample A7 at ON assertion. |
| Phase 3 | 3 | Closed: removed idle-start gating; host tests cover repeated ordinary commands. Functional playback after message commit works. |
| Phase 3 | 4 | Closed: cooperative v7 reception and deadline validation; physical maximum-length delivery confirmed. |
| Phase 3 | 5 | Deferred characterization, no software change: measure single-packet RF24 write latency only if useful; retain synchronous writes, no unverified asynchronous driver. Functional commands and remote keying pass. |
| Phase 3 | 6 | Closed: documentation reconciliation. |
| Phase 4 | 1, 4 | Won't fix: EEPROM erase utility documentation is intentional; auxiliary example bootloader timing limitation accepted. Actual auxiliary test passed. |
| Phase 4 | 2 | Closed: check receive deadline after reading a DATA frame, regression-tested (`eac5266`). |
| Phase 4 | 3, 6 | Closed: README warnings and documentation corrections (`d9092f9`). |
| Phase 4 | 5 | Closed: bounded slave follower diagnostics (`1f60386`), consistent speed/pause (`8643c10`) and explicit manual SET confirmations (`397556d`); refresh packets remain silent. Host and operator functional checks passed. |
| Phase 4 | 7 | Closed: design documentation reconciled (`f57503a`), with this final test record. |

All LP-01–LP-11 structural technical-debt resolutions in
[LONG_PASTA.md](LONG_PASTA.md) are implemented. The earlier
[TODO_PHASE1.md](TODO_PHASE1.md), [TODO_PHASE2.md](TODO_PHASE2.md), and
[TODO_PHASE3.md](TODO_PHASE3.md) are retained as audit history; this section
supersedes their open implementation/checklist status.

## 4. Deferred verification and known limitations

Separate from the successful essential hardware tests, the following are
not claimed to have been performed. They are retained for future
characterization if needed, not as unresolved v7 software defects.

| Area | Evidence and remaining work |
| --- | --- |
| GPIO/PWM and timing | D2, D5, D7 and basic control were tested. D3 inversion and adjustable PWM endpoints/on-next-ON behavior were not exercised on the actual board. Host GPIO and exact waveform tests pass. Scope/logic-analyzer measurement of all pulse widths, Morse spacing, debounce, startup gaps, fault indication precedence and measured jitter remains deferred. |
| AVR build/resource characterization | Near-final Nano build recorded above. Exact final AVR build, PWM-disabled Nano and Uno target builds against minimum dependencies, and worst-case stack measurement were not reported. Host Uno/no-PWM tests are not target builds. |
| Radio performance | Successful message/control delivery, slave lockout and timeout verified. Intermittent loss is a separate radio-link investigation. No measured RF24 single-frame write latency, maximum service gap (2 ms initial target), actual 10 ms frame pacing, 100 ms refresh cadence or RF FIFO/ACK capture supplied. Do not claim guaranteed delivery or timing bounds. |
| Fault injection | Host tests cover malformed/missing/duplicate/late frames, receive rollback, watchdog rollover, local TX failure, persistent hardware/EEPROM faults and reset handling. Remote ON loss/timeout tested physically; deliberate physical partial-transfer and persistent-fault injections not separately reported. |
| UART stress | Ordinary serial use, editor and maximum length verified. Actual 9600-baud finite-buffer saturation, lost delimiters, split LF/CR/CRLF under load and malformed-input stress were not separately measured. A delimiter dropped below the parser cannot be recovered; retain the documented limitation during exceptional synchronous stalls. |
| EEPROM compatibility | Functional persistence/banks verified. Exact four-bank byte dumps before/after old-firmware upgrade, legacy 240-byte full-area record, invalid initialized banks and interrupted in-place writes remain host-tested or deferred on hardware. No EEPROM migration implemented. |
| Other configurations/tools | Fixed-at-reset jumpers and role/fault guardrails host-tested; initial live configuration and supported master/slave/standalone behavior tested during development. No full physical jumper matrix, independent startup RF capture, scanner or destructive EEPROM reset utility test reported. Auxiliary circuit tested successfully. |

No additional software changes are proposed for these deferred checks.
Preserve the intended blocking exceptions (startup/fault, exclusive editor,
rare saves and synchronous master sends). Reopen an implementation issue
only if additional evidence identifies an actual defect.

## 5. Release disposition

The essential physical tests and host regressions are complete, and the
user requested preparation of the 7.0.0 release. Close the refactoring/audit
backlog on that basis, with the verification limitations above retained.
Release tagging, version updates and merging into `main` are separate
operations requiring approval.
