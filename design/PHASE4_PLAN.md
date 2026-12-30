# Phase 4 — Integration and verification: detailed implementation proposals

Status: steps 4.1–4.6 implemented/audit closed; ten essential Step 4.7 hardware checks passed. See [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) for results and deferred characterization.

Baseline: `PHASE3`, commit `9e50e06` on `v7`. Preserve the tag and `main`.
The detailed requirements and architecture remain in [V7.md](V7.md),
[RADIO.md](RADIO.md), [OUTPUT.md](OUTPUT.md), [PLAYBACK.md](PLAYBACK.md) and
[SERIAL.md](SERIAL.md). This document records the original detailed proposals and their implementation decisions for Phase 4 of
[IMPLEMENTATION.md](IMPLEMENTATION.md). Completed step proposals are retained as history; subsequent agreed decisions describe the implemented behavior.
Track the outstanding findings in [TODO_PHASE3.md](TODO_PHASE3.md) and the
chronological technical debt in [LONG_PASTA.md](LONG_PASTA.md).

## 1. Approach and boundaries

The pre-existing radio connectivity problem was resolved by correcting the
A5 jumper setting, as reported by the user after separate link diagnostics.
This restores the prerequisite for physical verification; the Phase 4 firmware,
RF reliability, electrical behavior and measured service latency still need
testing on the actual circuits.

The tagged baseline already has cooperative waveform timing, bounded ordinary
serial command collection, cooperative local key service, separate message
staging, status timers and extracted components. Reuse that work. Do not
introduce a second scheduler, a second playback engine or an independent
mode controller.

Preserve throughout:

- The reset-latched jumper roles, bank, radio channel/address/power and all
  supported wiring, including the existing unsupported-configuration check.
- The existing four 256-byte EEPROM banks and byte offsets: 240 bytes of
  message area, four-byte little-endian dot duration at 0xF0, pause at 0xF4,
  follower at 0xF8. No metadata, migration, additional writes on valid startup,
  or automatic repair. Keep 239-byte serial entry and 240-byte legacy sync.
- The existing serial command syntax, baud rate, editor semantics, diagnostics
  where applicable, all encoding modes and established waveform rules.
- One-way radio operation: no slave transmission, hardware ACKs, automatic
  retransmissions, discovery handshake, session IDs, completed-operation
  history or alternate protocol. A locally successful send is not a receipt.
- Blocking startup blinks, persistent FAULT, exclusive local message editing,
  rare synchronous EEPROM saves and occasional synchronous diagnostics.
  Keep on-demand A7 PWM sampling, as agreed in Phase 3.
- Do not refactor code merely to remove a delay(). Preserve ordinary waveform
  and key responsiveness; test explicit exceptions separately.

### Transmitter scheduling decision (agreed for step 4.3)

The earlier RADIO.md sections 4.3 and 6 propose asynchronous RF24 submission,
cooperative inter-frame pacing and manual preemption between frames.
The subsequent Phase 3 decision explicitly retained synchronous
whole-message transmission: explicit message sends are rare and the old
master waveform need not continue during them.

Agreed: keep whole-message sending synchronous with a 10 ms delay between
frames, while making the slave receiver cooperative. Serial/key input does
not preempt a synchronous send; the previous requirement for master manual
OFF to preempt between outgoing message frames is superseded by this
explicit exception. No asynchronous sender, job queue or polling input
from inside a blocking send is needed.

Single control-frame TX is a separate question (Phase 3 audit item 5).
Manual refresh introduces regular traffic, unlike occasional explicit
message/settings commands. Verify the minimum RF24 library implementation
and bound the effects of local TX failure. Retain the simplest time-critical
TX mechanism that satisfies the agreed behavior; do not introduce an
unverified asynchronous driver solely because radio.write() is synchronous.
If actual latency or its failure path requires a bounded asynchronous
operation, the approved solution must poll completion and enforce a deadline
with at most one payload in flight. Hardware timing and any final interval
tuning remain pending until working equipment is available.

## 2. Sequence and stage gates

| Step | Component | Primary result | Depends on |
| --- | --- | --- | --- |
| 4.1 | Application / ManualControl | Correct local mode policy and explicit output ownership | PHASE3 |
| 4.2 | Radio protocol codec | Isolated, tested v7 frame encoding and decoding | 4.1 (no transport change) |
| 4.3 | RadioTransport / Application / MessageStore | New message/control wire protocol and cooperative receive assembly | 4.1, 4.2 |
| 4.4 | Application / ManualControl / RadioTransport | Explicit remote manual operation, refresh and one-minute timeout | 4.1, 4.3 |
| 4.5 | OutputController | FR-14 D7 startup beep | Independent, scheduled here |
| 4.6 | All components | Integrated software audit, compilation/resource checks and documentation | 4.1–4.5 |
| 4.7 | Actual devices | Physical verification and release-readiness evidence | Working hardware and 4.6 |

Describe the next step and obtain approval before modifying its source.
Keep the sketch and regression suite buildable at every commit. Introduce
the new on-wire protocol as a coherent master/slave pair in 4.3, not as a
partially compatible intermediate firmware. No new tags, version changes or
merge into main without separate approval.

## 3. Step 4.1 — Application and ManualControl

Requirements: FR-03, FR-06, FR-10, FR-12; LP-02, LP-03, LP-06, LP-11;
Phase 2 item 3 (remaining mode-policy work).

### 3.1 Current issues

ManualControl currently uses a raw active-low level to enter key mode,
initializes its Debounce object on entry and samples debounced edges while
in that mode. Application cancels the playback cycle on take-over but exits
key mode as soon as serial bytes are available. The resulting behavior can
exit on a partial line or rejected command, and a key still held can re-enter
immediately. Slave local keying is not yet reset-only. PlaybackEngine's
enabled flag alone is insufficient to distinguish serial/manual ownership,
paused recovery and normal playback.

### 3.2 Proposed changes

- Initialize the existing D6 GPIOUtils Debounce early in setup and sample it
  once per ordinary service iteration, including during playback and manual
  mode. Retain the initial 5 ms debounce. Use the stable level for current
  key state and the existing keyDepressed()/keyReleased() edge interface
  (fell()/rose() for the active-low pin). A read replaces the edge flags;
  consume them in the same service pass. Do not duplicate the debounce
  algorithm or maintain a second raw/previous-key comparison.
- Preserve startup-held key intent as required by the auxiliary controller.
  If detected early in startup, select local-key mode after successful
  initialization, using the actual current debounced state, not a stale ON
  sampled before initialization. No RF operations on a fault or radio-disabled
  standalone. A deliberate master key action may produce a manual-state
  packet; ordinary master startup must not broadcast settings or text.
- Keep Application as the only owner of operating-mode transitions. A compact
  explicit mode enum is proposed where it replaces existing ambiguous flags:
  PLAYBACK (including idle empty message and timed pause), LOCAL_KEY,
  LOCAL_SERIAL, REMOTE_MANUAL, EDITING, RECEIVING, PAUSED, FAULT. Add states
  only when their behavior is implemented. EDITING/RECEIVING may instead be
  explicit transaction states if that avoids duplicated state; the essential
  rule is one logical signal owner. Do not create a separate mode-controller
  class. Configuration remains the immutable role; PlaybackEngine retains its
  own internal phase state and timer. Avoid redundant flags for the same mode.
- A newly debounced press enters LOCAL_KEY, cancels playback and any pending
  synchronization. Release drives OFF but stays in LOCAL_KEY. A continuously
  held key cannot create another entry event. An explicit accepted transmitter
  mode-changing serial action takes priority over a simultaneous key-entry
  request; a later deliberate depression may take ownership again.
- In transmitter LOCAL_KEY, collect ordinary commands cooperatively while
  continuing key service. Exit only on a validated mode-changing operation
  or entry into the exclusive editor; do not let the mere availability of
  bytes, a partial line, invalid command, timing setting or follower setting
  exit this mode. Keep SerialConsole's existing parsing and blocking editor;
  have its accepted actions call Application, rather than duplicating command
  validation in the mode logic.
- On editor entry cancel playback, pending sync, local manual ownership and
  (once 4.4 exists) refresh. Force local output LOW and transmit nothing,
  including no manual OFF. Ignore the key during the editor. On commit,
  reinitialize the existing debouncer from the actual pin level without
  consuming a synthetic press or replaying any editor-time events. Resume
  playback or idle if empty; a held key does not take over until it is
  released and depressed again. Deliberate clear exits appropriately.
- Slave LOCAL_KEY latches until reset, even with the key released. Ignore all
  packet types and any USB exit command; leave the existing radio configured
  as a receiver without servicing the FIFO, parsing/logging ignored packets
  or transmitting. Discard an active staged receive on key take-over once
  cooperative assembly exists in 4.3; that behavior cannot be fully
  implemented inside today's blocking legacy receive call in this step.
- Preserve the persistent fault latch and all output/status precedence.
  Use OutputController for all physical writes. No manual-mode setting is
  persisted, no automatic follower changes, no playback timers inside
  ManualControl.

### 3.3 Transition policy

| Accepted event | Result |
| --- | --- |
| Local key depression outside EDITING/FAULT | Enter LOCAL_KEY; cancel playback/pending sync; drive ON |
| Local key release in LOCAL_KEY | Drive OFF; retain mode |
| Transmitter ^0 / ^1 | Take LOCAL_SERIAL and apply requested state; no re-entry from held key |
| Transmitter ^ | Leave manual state, local OFF, restart after full P if nonempty; synchronize message once at pause expiry, immediately if empty |
| Start local edit | EDITING, local OFF, no radio traffic throughout editor |
| Valid editor commit or clear | Publish committed message, restart playback or stay idle if empty |
| Valid speed/pause in PLAYBACK | Cancel, save setting, wait full resulting P while OFF, restart from beginning |
| Valid speed/pause in manual/PAUSED | Save setting; retain ownership and current signal or paused state |
| Valid follower update | Persist and apply follower only; preserve waveform, cursor and mode |
| Incomplete/rejected ordinary command | No ownership, timing, EEPROM or transmission change |
| Slave local key entry | Exclusive LOCAL_KEY, ignore RF/USB until reset |
| Persistent FAULT | Inhibit logical output, cancel playback/pending operations, latch fault until reset |

The agreed explicit ^ workflow synchronizes only the message (no SPEED,
PAUSE or FOLLOWER). If leaving an asserted remote manual state, the existing
design additionally calls for a prompt manual OFF before the nonempty resume
pause or immediate empty sync; verify that exception as part of 4.4. It does
not apply to editor entry. Ordinary playback resynchronization must not
generate a gratuitous manual command.

### 3.4 Verification and completion

Extend manual.cpp, playback.cpp and serial/application regressions. Cover
startup-held and released-before-service keys, bounce, short presses,
held-key mode-changing commands, explicit ^0/^1 supersession, simultaneous
key/serial actions, settings in local manual mode, incomplete/invalid/overlong
commands, editor while held/released and no RF on entry, ^ pause and pending
sync cancellation. Assert D3/D5/D7 mapping, unchanged follower persistence
and no stale playback edge. For slave key mode, inject all existing legacy
packet types and USB input while key is asserted and released; verify no
dispatch/receive FIFO reads or slave TX, and physical reset is its only exit.

Keep the legacy radio packet format and pending receive limitations in 4.1.
No new remote timeout/refresh or protocol type yet. Host tests pass in all
three configurations; record hardware key/timing verification and 4.3/4.4
integration work separately. Close the software-only portions of LP-02/03
and the remaining ordinary mode-transition defect when verified.

**Step 4.1 status: implemented.** Application owns the explicit operating mode,
and ManualControl samples the GPIOUtils debouncer during ordinary service.
SerialConsole reports only accepted mode-changing actions for simultaneous-key
priority; this return value never gates playback. The master/standalone exits
key mode only on an accepted mode-changing action, and the slave remains in
local-key mode until reset. Startup-held intent and editor-exit rebaselining
are covered by the host regression harness. Speed, pause and follower settings
retain manual ownership; the resume pause and cancellation of pending sync
are preserved. Legacy message reception remains blocking; the receiver's
PAUSED mode distinguishes failed receive from normal playback. The new framing,
cooperative reception, manual OFF on leaving remote manual state, refresh and
timeout remain for steps 4.2–4.4. All 16 assertion suites per configuration
passed with undefined-behavior sanitization (PWM Nano, no-PWM Nano and Uno),
including 789 manual cases, 9 startup-held key cases and 495 playback cases.
All six waveform/radio reference traces are identical to the Phase 3 baseline;
the nine application references change only in D6 initialization/rebaselining
and the explicit playback-disabled state during local keying. RF packets,
serial text, EEPROM, and recorded delays are unchanged in those traces.
Physical verification and target compilation/resource measurements are
outstanding.

## 4. Step 4.2 — Radio protocol codec

Requirements: FR-09, FR-10, EE-01, RADIO.md sections 3–5; LP-10.

### 4.1 Proposed implementation

Create a small pure frame-codec interface (for example RadioProtocol.h/.cpp,
or equivalent focused functions). Select its final name and interface at the
step review. It operates on the caller's fixed 32-byte array and scalar
metadata, with no RF24, EEPROM, Serial, digital I/O, timer or heap dependency.
Do not create a copy of the message or a full sequence of outbound packets.
Use explicit byte serialization, not packed structs or AVR-specific int
sizes; expose typed packet meaning rather than legacy numeric token
interpretation. Reuse the same constants and validation on both devices.

| Byte(s) | Field |
| --- | --- |
| 0 | Magic/version 0xD7 |
| 1 | Frame type |
| 2–31 | Type-specific body; all unused bytes zero |

| Type | Value | Body |
| --- | --- | --- |
| BEGIN | 0x11 | Byte 2 length L; bytes 3–4 CRC-16, little endian |
| DATA | 0x12 | Byte 2 zero-based index; bytes 3–31 up to 29 text bytes |
| END | 0x13 | Same length and CRC as BEGIN |
| MANUAL_SET | 0x20 | Byte 2 absolute state 0/1 |
| MANUAL_REFRESH | 0x21 | Byte 2 absolute state 0/1 |
| SPEED | 0x22 | Bytes 2–5 uint32 dot milliseconds, little endian |
| PAUSE | 0x23 | Bytes 2–5 uint32 pause milliseconds, little endian |
| FOLLOWER | 0x24 | Byte 2 absolute enabled 0/1 |

- Zero the entire frame before populating any fields. Validate magic, type,
  body length/metadata bounds, exact 0/1 booleans and reserved-zero fields
  before any side effect. A DATA frame's expected byte count and padding
  depend on the active message length/index; expose validation with that
  context, not an assumption that the first zero is a terminator.
- Retain Application/MessageStore's timing validation outside the codec.
  Each timing setting is validated independently against the runtime-safety
  bounds in FR-05. The codec validates the representation, not the
  application's mode or persistence policy.
- Implement CRC-16/CCITT-FALSE over the original L text bytes, polynomial
  0x1021, initial 0xFFFF, no reflection or final XOR. Use a portable bitwise
  implementation (no RAM lookup table or AVR dependency) so the host and
  future non-AVR targets run the same code. Expose incremental calculation
  for each newly accepted fragment and a whole-message convenience function.
  Test vectors: empty 0xFFFF; ASCII 123456789 = 0x29B1; E = 0xF991.
  CRC includes original spaces/modifiers, not the frame header, padding or
  RAM/EEPROM terminator. It detects incomplete/corrupt assembly, not an
  authenticated sender.
- Validate L in 0–240. Number of DATA frames N = ceil(L/29), maximum 9.
  Validate 0 <= k < N before offsets; length of DATA k is
  min(29, L - 29*k). All final unused bytes must be zero. No NUL data,
  terminator, extra empty packet or normalization. Preserve MessageStore's
  existing validator for representability (e.g. leading 0xFF is rejected;
  unsupported but representable encoding characters remain accepted).
- Distinguish length/CRC mismatch, invalid header and invalid context so a
  later receiver can reject irrelevant traffic without causing a false clear
  or changing output. No sessions, sequence histories, reordering buffers
  or fragment bitmap.

### 4.2 Verification and completion

Add an isolated codec regression suite without a radio mock dependency where
practical. Verify exact 32-byte golden frames for all eight types, integer
endianness independently of EEPROM layout, CRC vectors and metadata equality.
Test all valid lengths 0–240, exact 29-byte multiples, 120-character issue #33,
239/240 boundary, over-capacity and invalid index values. Exercise old v6
markers, unknown types, invalid booleans, reserved nonzero bytes, invalid final
padding, NUL/leading erased sentinel context and uint32 boundaries. Use
guard/sentinel bytes around fixed buffers, sanitizer and generated malformed
frames with bounded execution. No application mode/persistence side effects
can occur through the standalone codec.

The isolated tests and the existing legacy suite must pass. Until 4.3,
the sketch still uses the Phase 3 wire protocol. No dual-protocol decoder
or partially upgraded master/slave pair is released.

**Step 4.2 status: implemented.** The stateless RadioProtocol namespace
operates directly on a caller-owned 32-byte frame. It classifies the header,
validates typed bodies and contextual fragment lengths, and computes the CRC
with portable, table-free C++. Metadata comparison and incremental CRC are
available for the receiver transaction in 4.3; sequence/timeout handling,
the leading erased-bank sentinel check and timing validation remain
outside the codec. Failed encoders and decoders leave their outputs unchanged.
The independent suite passed eight golden frame types, all 241 message
lengths (1,116 valid fragments), all 256 on-wire fragment indices for each
length, CRC vectors and split updates, malformed fields and 20,000 generated
frames. All existing assertions and 15 unchanged reference trace digests
passed in the PWM Nano, no-PWM Nano and Uno host configurations. Target flash,
SRAM and timing measurements remain outstanding. The sketch still transmits
and receives the legacy protocol; LP-10 closes only after 4.3 integration
and verification.

## 5. Step 4.3 — RadioTransport and cooperative receive

Requirements: FR-09, FR-10, EE-01; Phase 1 item 2, Phase 3 item 4;
LP-06, LP-10, LP-11.

### 5.1 Link setup and ownership

Keep RadioTransport the sole RF24 owner and retain one 32-byte frame buffer.
Use the validated Configuration values, CE/CSN and fixed SPI wiring. Set
32-byte static payload, 5-byte address width, RF24_1MBPS, 16-bit hardware
CRC, no dynamic or ACK payloads and no hardware automatic ACKs/retries on
both devices. Verify the APIs on RF24 1.4.7 before changing initialization or
link methods. Master configures the writing pipe only; slave begins listening
on its existing pipe. Skip RF initialization and I/O entirely in standalone.
No normal role changes, IRQ wiring, reply windows or slave ACKs. Clear stale
hardware FIFO state on initialization where appropriate, not routinely on
bad frames.

Use the 4.2 codec at both ends; remove the old token decoding and legacy
zero-terminated message assembly. Introduce typed send/receive operations
gradually in the same protocol-switch commit. Keep Application in charge
of validated actions and output ownership; transport must not independently
enable/disable playback or drive GPIO. MessageStore remains the only
persistent storage owner. Do not copy the message/staging buffers.

### 5.2 Master message transmission

Build BEGIN, zero to nine indexed DATA frames and END, one at a time from
the stable committed message from MessageStore. Compute CRC and exact
length first; fill each DATA directly from the buffer. BEGIN and END both
carry matching metadata; L=0 still sends BEGIN and END. No extra terminator.
Ordinary reset does not send text/settings. A valid editor commit or clear
publishes once; ^ sends the committed text once after the full master pause
P for a nonempty message (immediately if empty). No setting transmission
as a side effect of synchronization. Slave starts on successful commit
without a second pause.

As agreed in section 1, use the existing synchronous
message-send call for the rare deliberate transfer. Stop the master waveform
when required by the mode action; start local playback independently of
transmission success when the action is complete. Do not sample commands or
key events from inside the transfer. Use one bounded radio operation per
frame and retain explicit inter-frame pacing. Use the agreed
10 ms delay between packets (the legacy delay was 100 ms);
measure real receiver FIFO service before tuning. There is no need to
maintain the old waveform during the transfer. Stop on the first local TX
failure, do not send remaining fragments/END, log the local failure and allow
a deliberate resend. Master-side local commit remains valid regardless of
delivery.

Keep occasional setting and MANUAL_SET transmission one-shot, typed and
validated in the existing action path. Introduce the new packet type
MANUAL_REFRESH, but defer generating and acting on refreshes and the
remote watchdog to 4.4. No automatic repeated messages/settings or fake
acknowledgments. Avoid adding a second full TX message buffer or pending
packet queue. Never let an obsolete manual ON be sent after a newer OFF.

### 5.3 Slave message reception

Replace the inner receiveMessage() waiting loop with bounded normal service:
read/process at most one available frame per main-loop pass and return. Observe local key,
fault and timeout priority before admitting more frames or starting output.
Re-use the scratch frame immediately after consuming its fields; no saved
pointer into it. No wait for a following packet.

Transport owns only assembly metadata and receive inactivity timer:
expected total length, expected CRC, running CRC and next fragment index
(the staged length is already known to MessageStore). Use GPIOUtils
OneShotEvent as both active-transaction state and inactivity deadline; initialize/restart for valid BEGIN or newly accepted
expected DATA only. Begin with the existing specified 1000 ms inactivity
timeout. An elapsed timer must not be kicked by duplicate, rejected or
unrelated packets. On expiry, abort staging and notify Application; service
continues without a blocking wait.

| Frame/event | While idle | While assembling |
| --- | --- | --- |
| Valid BEGIN | Initialize staging, stop old output, start deadline | Discard old staging, replace metadata and start new deadline |
| Expected valid DATA | Ignore without BEGIN | Check index, expected length, padding and representation; append and advance |
| Already accepted DATA | Ignore without BEGIN | Compare against staged bytes; identical duplicate ignored without extending deadline; conflict aborts |
| Missing/out-of-order or invalid transaction DATA | Ignore outside transaction | Abort incomplete transaction |
| END | Ignore without BEGIN, including a late END | Require all bytes, metadata match, representation and CRC; commit or abort |
| Unrelated/unknown malformed frame | Reject/report without stopping normal playback | Reject/report without extending or otherwise altering valid assembly |
| Valid explicit manual command | Apply mode policy | Cancel staging, then give eligible manual command ownership |
| Local key take-over / FAULT | Apply priority | Abort staging, disarm receive deadline; new higher-priority owner wins |
| Inactivity expiry | Nothing | Discard staging, retain old committed data and enter PAUSED/OFF |

Application should cancel/deassert playback and prior remote manual state on
accepted BEGIN. Verify before committing; use the existing MessageStore
RADIO staging API, including its capacity of 240 bytes and rejection of
embedded NUL/leading erased sentinel. On successful END, synchronously
commit the complete staged message to RAM/EEPROM with output stopped,
disarm the receive timer and resume from the beginning if allowed by
Application, idle if L=0. A 240-byte legacy message has no terminator in
the EEPROM message area; do not overwrite the speed field at 0xF0.
Failure (including a lost END) discards only staging, preserves previous
committed data and EEPROM, leaves PAUSED OFF, and issues a bounded diagnostic
and the existing one-second communication-error indication. It does not
restore an old assertion or old waveform. A late isolated END can never
clear the message. A subsequent valid BEGIN/END transaction or explicit
eligible mode action can recover without a reboot. Timers and assembly
metadata are volatile only.

Recognized malformed DATA/END abort an active assembly; malformed BEGIN,
unknown headers and invalid controls do not change active assembly. Enforce
the existing frame/header validation and failure policy. Do not
invent identity/session fields to disambiguate independent transactions.
Validate settings independently of assembly unless a documented mode action
supersedes it; invalid standalone controls must not interrupt normal playback
or reset receive deadlines. Before a synchronous EEPROM save, check higher
priority state and deadline; repeat appropriate checks afterward.

### 5.4 RF errors and diagnostics

Preserve the specific persistent fault startup diagnostics. Distinguish
unreachable peers, malformed/missing packets and recoverable TX errors on
a functioning chip from *confirmed* radio hardware fault. The latter
enters Application FAULT once, stops output and pending work, and requires
investigation/physical reset. No automatic reinitialization. A failed write
or missing message alone is not proof of hardware failure. Verify failure
path/API duration before claiming bounded service. If necessary, use the
RF24 1.4.7 status/FIFO completion APIs and explicit local TX deadline
(20 ms is a proposed initial value in RADIO.md); keep one in-flight payload,
never interpret completion as receipt, and safely clear stale TX only
when required. Measure the time-critical single-packet path in 4.7.

Reuse the existing status timer instead of adding a blocking error blink.
Bound work and coalesce/drop repeated nonessential invalid-packet diagnostics
if they would flood UART TX during normal service; preserve a specific
persistent fault diagnostic once. Local manual key mode must neither drain
nor log incoming radio traffic. No unconstrained operation queues.

### 5.5 Verification and completion

Update the mock RF24 and transport/application tests to exercise the actual
new encoder/decoder and explicit link settings, not duplicate production
logic in the mock. Test all message lengths 0–240 end-to-end; inspect exact
frame count/order/CRC and deliberate empty BEGIN/END; assert unchanged
settings and writes confined to selected bank. Receivers playing unrelated
stored text must stop immediately on valid BEGIN, not wait until message end.
Inject missing, reordered, repeated identical/conflicting frames, bad CRC,
invalid metadata/padding/representation, oversized message, timeout across
millis() rollover, late/missing BEGIN/END, replacement BEGIN, independently
reset peers, lost complete send, local TX failures and deliberate resend.
Verify an incomplete or invalid transaction cannot mutate committed RAM,
EEPROM or restore output. Test local key take-over during receipt, manual
SET during receipt, settings/follower control continuity, ignored RF while
slave LOCAL_KEY, no slave TX/ACK, no editor traffic and ordinary reset
silence. Simulate a full RX FIFO and check that key/status service does not
wait for the next fragment; use a mock clock rather than real delays for
the receiver. Test the 1000 ms deadline at before/at/after expiration.

The protocol change intentionally changes radio and application reference
traces. Inspect the actual differences against the new specification; do not
bless unrelated waveform, settings, GPIO or EEPROM changes by updating
hashes blindly. Re-run all host configurations. Both participating physical
peers must be upgraded together after this step; no legacy compatibility
fallback or partial rollout. Record hardware verification pending. The
late-terminator ambiguity and legacy blocking receiver are resolved in
software after tests; finalize mode and remote timeout checks in 4.4.

## 6. Step 4.4 — Remote manual-control refresh and timeout

Requirements: FR-06, FR-10, FR-11; RADIO.md section 5.3, OUTPUT.md section 7.

### 6.1 Master refresh

Use existing Application/ManualControl manual ownership from 4.1 and typed
MANUAL_SET/MANUAL_REFRESH from 4.2–4.3. Manual state is absolute, not a toggle.
Transmit one immediate explicit MANUAL_SET for ^0/^1, deliberate key entry
or debounced key depression/release; then periodically report the current
manual state while the master owns manual output, including OFF. Use a
GPIOUtils PeriodicTimer initialized stopped, period 100 ms (agreed initial
value), start or restart when manual control begins or an explicit state
changes. Only one current-state refresh when due; no catch-up burst. Stop
the timer on retirement of manual ownership, editor entry, playback resume,
fault or reset. Standalone never submits a radio operation.

Do not retain stale queued ON or refresh frames; an explicit OFF or newer
state always wins, and an explicit mode-changing message/command cancels
old refresh. This is periodic current-state reporting, not retransmission
of an earlier command, setting or text. Explicit ^ from an asserted manual
session applies the documented OFF behavior before the nonempty resume pause;
ordinary ^ synchronizes only the message, never settings. Exclusive editor
entry is the exception: stop refresh and output locally, transmit nothing
until successful commit. An independently playing slave continues unchanged;
an already remote-ON slave must rely on its one-minute timeout if refreshing
stops. Do not send a boot refresh or restore a manual state from EEPROM.

Because refresh traffic is periodic, review the normal and failed RF24
single-packet send path before choosing whether bounded polled TX is needed.
A simulator cannot establish RF24 or SPI worst-case duration. If a
cooperative TX slot is adopted, keep at most one in-flight payload and the
latest manual state only; explicit SET has priority over refresh, and a
newer OFF supersedes unsent ON. No retry mechanism. Do not assume zero
hardware latency merely because ACKs/retries are disabled.

### 6.2 Slave remote watchdog

Use a GPIOUtils SoftWatchdog with 60,000 ms timeout. The existing operating
mode and asserted remote logical signal determine when the watchdog is
armed; use the appropriate existing mode/state rather than another
independent ownership flag. A SoftWatchdog reports expired until kicked;
an accepted OFF or transition out of remote ON makes it ineligible.
A begin/kick occurs only for an accepted explicit SET ON or eligible ON
refresh. No timeout for autonomous playback/manual OFF/local key. Check
expiry before accepting further ON traffic in an ordinary service pass,
including a late/queued refresh at the deadline, and after any synchronous
operation. When elapsed, drive OFF, enter PAUSED, revoke remote ON and
emit the existing one-second error indication and one diagnostic. Do
not resume playback automatically. No separate persistent recovery latch:
a later valid explicit ON or successful deliberate new message can recover.

| Received event | Expected result |
| --- | --- |
| MANUAL_SET ON | If eligible, cancel playback/staging, acquire REMOTE_MANUAL ON, start/kick watchdog |
| MANUAL_SET OFF | If eligible, cancel playback/staging, acquire REMOTE_MANUAL OFF, disarm watchdog |
| MANUAL_REFRESH ON in REMOTE_MANUAL ON | Maintain output and reset deadline |
| MANUAL_REFRESH ON in OFF, PLAYBACK, PAUSED or after reset | Ignore; never initiate ON or kick watchdog |
| Valid MANUAL_REFRESH OFF | Recover a missed OFF and establish safe remote OFF when eligible; disarm watchdog |
| Accepted message BEGIN | Revoke remote ON, disarm watchdog, output OFF, begin staging |
| Successful END | Release old remote ownership and resume message/idle |
| Failed receive | Stay PAUSED OFF; do not restore stale ON |
| Slave LOCAL_KEY or FAULT | Ignore remote traffic; no watchdog ownership |
| Deadline at 60,000 ms without eligible ON | PAUSED OFF, diagnostic and finite error indication |
| Later explicit MANUAL_SET ON or successful deliberate message | Eligible recovery without an intervening OFF |

An OFF refresh must never assert output. Agreed and implemented: ignore
OFF refresh while RECEIVING (already safely OFF), so a refresh alone does
not cancel a new transaction; a valid explicit MANUAL_SET OFF does supersede
that transaction. An OFF refresh also leaves PAUSED or REMOTE_MANUAL OFF
unchanged; in PLAYBACK or REMOTE_MANUAL ON, it establishes remote OFF. Preserve the agreed role/fault precedence and
do not introduce replay metadata. Timing and follower commands must retain
remote manual ownership and the current signal; they do not reset the
watchdog. In rare synchronous saves re-evaluate timeout/fault after the save.

### 6.3 Verification and completion

Use a simulated monotonic uint32 millisecond clock, and independently reset
the master/slave mock state. Test immediate SET then 100 ms periodic refresh,
depression/release, ^0/^1, repeated explicit identical SET, sustained remote
ON under refresh, missed initial ON (refresh cannot initiate), missed OFF
(recover via later OFF refresh or watchdog), refresh cessation at editor
entry, power/reset during an assertion, unrelated/invalid frames and
setting traffic not kicking timer, expiration at 59,999/60,000/60,001 ms,
rollover, and a queued late ON refresh after timeout. No expiry indication
while remote OFF, local manual or normal playback. Test valid explicit
ON recovery and successful sync recovery without intervening OFF, BEGIN
during manual ON, explicit SET during receipt, new local key taking priority,
fault cancellation and no stale queued ON on recovery. Test no catch-up
refresh burst after late service/synchronous EEPROM save, no full message
retransmission, no packets from slave or standalone and no radio/refresh
while editing. Verify normal waveform and output ownership in all tests.

Update the regression runner to link the required GPIOUtils implementations
(e.g. PeriodicTimer and SoftWatchdog) against the specified minimum library
version when needed. Run every host configuration. FR-11's logic can be
verified in the harness; physical key latency, actual refresh cadence and
the one-minute timeout at the device remain pending in 4.7.

## 7. Step 4.5 — OutputController (FR-14, nice to have)

This is an independent, deliberately simple change. Retain the existing
blocking startup indication in blinkRadioStartup(). During each existing D2
HIGH pulse, also write D7 HIGH; write D7 LOW when the pulse ends. Master one
100 ms HIGH pulse; slave two 100 ms HIGH pulses separated by 100 ms LOW.
Do not change D3, D5, follower setting, EEPROM, timers or error-state
arbitration. Do not route this through the general invalid-character or
runtime error blink routines: it is an initialization-only indication on
successful enabled-radio startup. Radio-disabled and fault cases retain
their preexisting behavior; no new successful startup beep when radio
initialization fails. No concurrent activity requires a non-blocking solution.

Test exact D2/D7 GPIO trace and delays, initial/ending D7 LOW, slave gap
LOW, no extra primary signal transitions, no changed follower setting,
and no startup pulse in standalone or on a radio fault. Update only the
expected startup traces, check all host configurations, then verify the
audible/visible indication on physical boards when available. No new
dependency or timer.

## 8. Step 4.6 — Integration and final software audit

### 8.1 Cross-component integration

Review Application.service() and accepted action paths for a single mode
owner. Verify FAULT and the slave LOCAL_KEY latch, remote timeout/explicit
OFF, receive deadlines and eligible playback/manual ownership. Test same
iteration events and priority (e.g. local key vs BEGIN/END, timeout vs queued
ON refresh, explicit serial mode-changing action vs local entry, full-P
resume expiry vs newer serial command, new BEGIN vs incomplete assembly).
Perform bounded work before new output assertions. Confirm that persistent
faults cannot lead to playback, key output, radio operations or EEPROM
repair and that finite communication error expiry does not imply resume.

Verify the complete USB command workflow, explicit clear and invalid editor
retry, 63-byte line prefix/truncation preview, 239-byte staging, CR/LF/CRLF,
invalid/partial command handling and no radio or key service during editing.
Verify independent timing settings, including a speed accepted by a master
with a longer pause than the slave. Verify all bank/settings offsets, legacy
full-area message, changed-byte
only EEPROM writes, read-only valid reset, unused-bank initialization and
invalid initialized-bank fault. Verify reset-held auxiliary key workflow
and unchanged follower/ADC behavior (on-demand sampling, not background
sampling). Retain Phase 3 uninterrupted waveform/encoder trace tests; no
need to change Encoder or PlaybackEngine to accommodate packet framing.

**Hardware test correction to FR-05:** removed the former 10T <= P and
one-day pause restrictions. Timing values are now independently positive
and bounded only by uint32_t representation and 12T overflow. This avoids
rejecting a valid setting because the receiving device has a different
value for the other timing setting. No radio protocol or EEPROM layout change.

**Phase 4 audit item 2:** recheck the receive inactivity timer after reading
a DATA packet, before accepting it or extending the assembly deadline. The
regression covers DATA processed just before and at expiry, including
milliseconds rollover, and rejects subsequent orphaned DATA/END frames.

### 8.2 Tests and resource audit

- Run the checked-in host regression harness after every step, retaining
  PWM Nano, no-PWM Nano and Uno configurations, GPIOUtils 2.4.4 minimum and
  undefined-behavior sanitizer where available. Run the same suite under
  Cygwin if available. No weakening of relevant assertions; update only
  reviewed expected trace differences and record their reason.
- Add end-to-end tests for all v7 lengths, packet fault scenarios, refresh
  loss/expiry, role and mode-state combinations, time arithmetic and every
  previously open audit reproduction. Exercise actual source, not a
  reimplementation of the protocol in the test runner. Record pass counts
  and configuration/dependency versions.
- Compile for the actual AVR classic Nano (both PWM/no-PWM) and Uno using
  RF24 1.4.7 and GPIOUtils 2.4.4 or versions tested as the supported minimum.
  If the toolchain/boards cannot be accessed, hand off compilation and
  physical tests explicitly rather than reporting them as passed. Compare
  flash, static RAM and estimated/measured stack headroom with baseline:
  initial Nano 16,476 bytes flash / 883 bytes static RAM; PHASE1 13,162 /
  638 bytes. Record actual PHASE3 and Phase 4 target builds when available.
  Host sizeof values are not AVR memory measurements. Try worst-size
  message, nested diagnostic/storage operations and concurrent normal
  traffic when assessing stack margin.
- Retain one committed buffer, one shared staging buffer, one radio frame
  and small metadata/timer state. Audit for dynamic allocation, hidden
  temporary copies, large arrays on stack, duplicate protocol/mode logic,
  stale flags and redundant timer state. Do not optimize simply to lower a
  reported host memory number.

### 8.3 Documentation and audit close-out

Compare the implementation against V7.md, RADIO.md, OUTPUT.md and
PLAYBACK.md; reconcile the documented blocking exceptions and any
approved scheduling changes, actual packet format, tested dependencies
and hardware timings (mark proposed values as such until measured).
Update README and upgrade warnings for the incompatible radio protocol:
upgrade both radio endpoints, retain EEPROM and wiring, no automatic
migration or acknowledgment. Document actual serial and key behavior and
FR-14 if implemented.

Audit all FR-01–FR-14, TODO_PHASE3 and LONG_PASTA against source/tests.
Track the detailed verification status separately from implementation.
Items resolved in host remain hardware-pending where appropriate. Identify
new defects or debt in a numbered audit table before changing anything
further. Carry forward unresolved findings and the physical test checklist
rather than silently marking the project verified. No release or main
merge as part of this software audit.

## 9. Step 4.7 — Physical hardware verification and release readiness

The original detailed test plan below is retained. The ten essential physical
tests passed; actual results, audited dispositions and deferred measurements
are recorded in [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md).

Working hardware is a prerequisite for this step, not for 4.1–4.6.
Troubleshoot the old radio-link failure separately; establish a known-good
one-way RF link before interpreting a Phase 4 radio failure. Record physical
test rig, firmware revision, effective jumpers/channel/address/power,
libraries/compiler, build size, measurements and pass/fail evidence.

| Area | Physical test |
| --- | --- |
| Configuration | Actual Nano/Uno supported configurations, reset-only jumpers, standalone without radio, unsupported setup and correct specific fault diagnostic |
| GPIO/FR-14 | D5/D3 inverse/PWM/ADC endpoints, D7 follower, D2 status, startup pulse widths and gap on master/slave, fault precedence, duty adjustment on next ON |
| Playback/keys | Dot/dash/gaps/pause/encoding, local key debounce and held reset/release, simultaneous serial/control responsiveness, rollover/service latency |
| EEPROM | All four banks and existing legacy records, full-area 240-byte message, read-only reset/upgrade, 239-byte serial limit, valid clear and rollback, invalid initialized data with no automatic repair |
| Serial | Physical 9600-baud RX-buffer limit, 63-byte line and lost delimiter scenario, CR/LF/CRLF and input under normal load, editor/persistence timing, documented limitations during intentional stalls |
| Radio settings/link | Verify effective static 32-byte payload, link CRC, channel/address/power, RX FIFO servicing, no slave transmission including hardware ACKs, disabled auto-retries, local failure handling |
| Transfer | Issue #33 120-character case; all boundary lengths; reception during mark/gap/repetition pause; loss/corruption/late END, explicit clear, reset either peer, ^ resync and retained independent settings |
| Manual radio | Key and ^0/^1 latency, refresh interval, sustained ON, lost OFF, deadline 60 s, no spurious recovery from late ON refresh, explicit recovery, local slave key lockout until reset |
| Timing/measurement | Measure actual single-frame TX normal/failure duration, normal radio-service gap (initial target at most 2 ms), waveform jitter outside agreed exceptions, inter-frame pacing and EEPROM save latency |
| Auxiliary | Existing reset/key controller (FR-12), frequency scanner and EEPROM tools where applicable, existing USB workflow |

The hardware test plan should include logic-analyzer evidence where
practical and record why any candidate timing change is needed. The
100 ms refresh interval and 10 ms frame pacing are initial proposals for
measurement; the one-minute remote ON timeout is an agreed requirement.
Do not claim measured bounds from host mock time or a locally successful
TX.

When actual verification is complete, perform the final review with the
user, reconcile outstanding audit/debt records, and prepare release notes
and version changes only when authorized. Verify both endpoints are on
the new wire protocol. If the hardware remains unavailable, we can
finish Phase 4 software work and explicitly record its conditional test
status, but cannot declare the actual radio system fully verified.

## 10. Decisions and audit disposition

- 4.1: implemented; minimal representation of mode ownership, exact service/edge
  priority, startup-held and editor-exit rebasing. No separate held-key
  lockout flag or redesign of the console/editor.
- 4.2: implemented; RadioProtocol and portable CRC with host test vectors. No change
  to the agreed wire format.
- 4.3: agreed and implemented: synchronous message sending with 10 ms
  between packets, one-frame-per-pass RX dispatch, and malformed active
  DATA/END abort policy. No change to EEPROM or serial grammar.
- 4.4: implemented and agreed: 100 ms refresh and 60 s remote watchdog,
  safe OFF refresh handling during assembly and synchronous single-packet
  TX retained pending hardware measurements. No automated retransmission.
- 4.5: implemented; direct D7 startup pulses only, host verification complete.
- 4.6: final software audit performed; host regressions pass, including
  the receive deadline correction and independent timing settings.
  - Item 1 (EEPROM utility documentation): Won't fix, as intended.
  - Item 2 (RX deadline after reading a frame): fixed with regression tests.
  - Items 3 and 6: README updated, including v7 protocol incompatibility.
  - Item 4 (auxiliary startup example): Won't fix.
  - Item 5 (slave follower diagnostics): fixed with bounded confirmation
    and regression tests; no change to radio or playback behavior.
  - Item 7: design documentation reconciled with implementation.
  - Follow-up: consistent bounded slave speed/pause and explicit manual SET
    diagnostics, with regression coverage; refresh packets remain silent.
- 4.7: ten essential physical tests passed, including the actual auxiliary
  controller, maximum-length transfer, EEPROM persistence/bank selection and
  the remote manual-control timeout and explicit recovery. Near-final Nano
  build recorded. All software audit items closed; exact target/resource,
  GPIO/PWM and timing instrumentation, fault injection and other deferred
  physical checks are documented in [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md).
  Intermittent packet loss remains a separate hardware-link investigation.

No release or merge is authorized by this plan.
