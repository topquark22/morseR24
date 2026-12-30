# morseR24 v7 — Output and manual control design

Status: agreed design; not implemented (tuning parameters subject to hardware testing).

Parent design: [V7.md](V7.md). Related designs: [PLAYBACK.md](PLAYBACK.md), [RADIO.md](RADIO.md) and [SERIAL.md](SERIAL.md).

## 1. Requirements and scope

- Preserve HW-01: existing supported circuits, pin assignments, active levels, jumpers, optional PWM adjustment, code key, LEDs, follower and auxiliary controller. No wiring changes.
- Preserve SER-01: existing `^0`, `^1`, `^`, `>0` and `>1` commands; no new commands or mandatory configuration. Retain the key-driven test mode without its blocking loop.
- Preserve EE-01: only the existing follower setting is persisted by this subsystem, in its existing field. No persistence of manual ownership, output levels, PWM duty, faults or timers.
- Service the key, output, radio and serial cooperatively during ordinary playback and transmitter/remote manual operation. Slave local manual-key mode ignores radio traffic until physical reset. Rare message entry, message changes, timing changes and synchronous EEPROM saves have the exceptions defined in V7.md and SERIAL.md.
- Keep the logical signal independent of physical PWM, follower enable and status indications. Do not let the playback engine, radio receiver, command parser or status timer write output GPIO independently.

This design covers the output controller, the local key/manual state machine and application-level arbitration with remote manual control. The radio framing, sequencing and loss policy are specified in RADIO.md. It is not a redesign of the encoder or the hardware.

## 2. Existing behavior and compatibility

| Pin | Existing function | v7 ownership |
|-----|-------------------|--------------|
| D2 | Active-high red error/status LED | Output Controller (status) |
| D3 | Inverted logical Morse/manual signal | Output Controller |
| D5 | Primary Morse/manual signal, PWM where supported | Output Controller |
| D6 | Active-low code key (`INPUT_PULLUP`) | Manual Control / GPIOUtils Debounce |
| D7 | Active-high optional signal follower and error indicator | Output Controller |
| A7 | Analog duty adjustment on classic Nano, if PWM enabled | Output Controller / GPIOUtils Dejitter |

D4 still disables the radio; D8 selects master/slave at reset. D9 is CSN, D10 is CE. Nothing in this design changes those assignments. The RF-NANO with CE on D7 and CSN on D8 remains unsupported.

The existing `setOutput()` couples the three signal pins but only writes D7 when the follower is enabled; `setErrorIndicator()` also writes D7. This can leave a stale follower level, or clear a live follower while clearing an error. The existing `setFollow()` updates EEPROM but does not immediately reconcile the pin. ADC reads are tied to ON requests through `setOutput()`, so a held ON signal need not reflect movement of the adjustment. The Phase 3 audit explicitly accepts this behavior. `testRoutine()` forces the follower on in RAM, follows the key in a blocking loop, and exits on serial byte availability. These are reasons to centralize output resolution and explicitly model manual ownership rather than just replacing delays.

Preserve the following useful behavior:

- D3 is the inverse of the logical signal, **not** a complementary high-frequency PWM output. D7 is digital, never PWM.
- A code-key press enters latched manual/test mode; releasing the key turns the signal OFF but does not resume the message. Subsequent presses/releases produce the manual waveform.
- Manual-key monitoring uses the configured follower setting, just like other output modes. A user who wants to monitor keying audibly from another room must first enable the follower with `>1`. Unlike the existing test routine, v7 does not force the follower on in manual key mode.
- Explicit serial manual ON/OFF leaves the message stored. A deliberate resume restarts it from the beginning, including synchronizing the slave in master mode.
- The slave independently plays its stored message in normal mode, which need not match the master's message or timing settings. Absence of a master or entry into its editor is not in itself an error or a playback timeout.

## 3. Modules and state

Use one dynamic output owner, selected by the Application / Mode Controller, distinct from the immutable role (STANDALONE, MASTER, SLAVE).

```mermaid
flowchart TD
    KEY[D6 / Debounce] --> MAN[Manual Control]
    SERIAL[Validated USB action] --> APP[Application / Mode Controller]
    RX[Validated radio events] --> MAN
    RX --> APP
    MAN --> APP
    APP --> PLAY[Playback Engine]
    PLAY --> APP
    APP --> OUT[Output Controller]
    STATUS[Status requests and pattern timer] --> OUT
    ADC[A7 / Dejitter] --> OUT
    APP --> TX[Master radio service]
    OUT --> PINS[D5 / D3 / D7 / D2]
```

| Component | Responsibility |
|-----------|----------------|
| Application / Mode Controller | Chooses the current owner and permits or cancels playback, manual state, message operations and faults. Handles persistence requests and precedence. |
| Manual Control | Samples the key and reports debounced transitions; tracks manual source, current state, eligibility for new key entry, remote manual-control timeout and explicit recovery rules. Reports master manual-state changes to the controller/transport. |
| Playback Engine | Supplies the current logical phase while playback owns the signal. Has no physical pin access. |
| Radio Transport | Accepts/sends typed operations as specified in RADIO.md. Provides packet validation and completed-message events; never changes GPIO. |
| Output Controller | Applies the selected logical signal, duty, current follower policy and status pattern to the four output pins. Owns pin initialization, GPIO writes and effective output cache. |
| Message Store | Loads and persists the configured follower boolean with the other existing settings. Does not drive D7. |

These are responsibilities, not a requirement for separate heavyweight classes. A few small state records suffice. Avoid virtual dispatch, event queues containing future marks, per-pin timers and dynamic allocation.

### 3.1 Logical mode

| Mode | Signal source | Behavior |
|------|---------------|----------|
| PLAYBACK | Playback Engine | Repeat the committed message; empty message means OFF. |
| LOCAL_KEY | Debounced D6 level | Latched key-driven mode on any supported role; on a slave ignore all radio traffic and exit only by physical reset. |
| LOCAL_SERIAL | Explicit ON/OFF latch | Master/standalone only; distinct from LOCAL_KEY. |
| REMOTE_MANUAL | Accepted absolute manual state | Slave only; an asserted output is subject to the remote manual-control timeout in RADIO.md. |
| EDITING / RECEIVING | OFF | Local exclusive editor or cooperative slave staging; retain committed text until valid commit. |
| PAUSED | OFF | Failed active reception or remote manual-control timeout. |
| FAULT | OFF | Unsupported configuration, confirmed radio hardware failure or genuinely invalid initialized EEPROM; requires physical user attention and reset. Report the specific cause on the console and keep status/diagnostic service running. |

No implied fallback owner. Only an explicit mode transition can give playback or a manual source control. A paused or empty message is not equivalent to manual OFF: the latter still has an owner and, for remote control, timeout state. A fault indicator alone is not a mode change.

### 3.2 Controller interface

Logical operations, not final method signatures:

| Operation | Effect |
|-----------|--------|
| Initialize outputs | Establish OFF and inactive status before enabling output directions. |
| Apply logical state | Drive the current selected signal; update all dependent pins from one authoritative value. |
| Set configured follower | Recompute effective D7 immediately without changing the playback cursor or primary signal. |
| Service duty | Update sampled duty; if the logical signal is ON, apply new D5 duty immediately. |
| Set/clear status reason; service pattern | Recompute D2 and D7 according to section 5. |
| Force OFF | Inhibit the selected signal immediately. The application also cancels/invalidate its old ownership and pending requests, preventing later reassertion. |

Only the application calls ownership-changing operations. The Output Controller does not interpret serial input, read EEPROM, schedule radio traffic or decide whether remote manual control has timed out. Applying a logical phase is synchronous and bounded: apply its edge first, then let the playback engine start its phase timer, as required by PLAYBACK.md.

## 4. Output mapping and PWM

### 4.1 Mapping

Let S be the selected logical signal (0 or 1), Q the current duty (0–255), and F the configured follower.

| S | D5 (PWM build) | D5 (digital build) | D3 | D7 without error override |
|---|----------------|--------------------|----|---------------------------|
| 0 | 0 (LOW) | LOW | HIGH | LOW |
| 1 | Q | HIGH | LOW | HIGH if F, otherwise LOW |

D2 does not depend on S. Status arbitration for D7 is an additional rule, not another signal owner. With Q = 0 and S = 1, D5 is physically LOW but D3 is LOW and an enabled D7 is HIGH; neither D3 nor D7 is derived from the duty or the instantaneous voltage on D5. Do not turn an ON request into an OFF mode merely because the duty adjustment is zero.

Keep the last applied physical values to avoid redundant writes. Resolve all dependent outputs on every relevant change (S, Q, F or status), not just on a playback edge. Initialize the cache as unknown so startup writes are not skipped. On deassertion, explicitly disable PWM on D5 using the appropriate core API (`analogWrite(D5, 0)` in a PWM build); D3 then goes HIGH. On assertion, set the inverse LOW before driving D5 HIGH/PWM. The writes need not be simultaneous, but they must occur within the bounded application step, not on separate timer ticks. Verify actual transition behavior with the Arduino core; do not reprogram timers or add an interrupt waveform generator.

### 4.2 PWM conditioning

Retain the existing build selection: PWM is enabled by default when the board exposes A7 (classic Nano), unless `MORSER24_NO_PWM` is defined. The classic Uno and explicitly disabled builds do not reference or sample A7 and use digital D5. Preserve hardware PWM frequency and resolution of the AVR core.

- Use GPIOUtils 2.4.4 or later through `<GPIOUtils.h>`. On Nano, A7 is analog-only: no `pinMode(A7, INPUT)`, digital read, pullup or EdgeDetector. The corrected `Dejitter::begin()` handles analog-only AVR pins.
- Initialize the ADC conditioning and duty before the first ON request. Use a small noise deadband and endpoint snap (agreed starting values: 2 ADC counts each), sample with `Dejitter::read()` and convert using `adcToU8()`. The latter scales 0–1023 to 0–255 with rounding and 32-bit intermediate arithmetic on AVR. Preserve exact zero and full-duty endpoints.
- Retain the existing on-demand sampling: after initialization, read A7 using `Dejitter::read()` when applying an ON request, and apply the resulting duty to D5. Do not sample A7 periodically or during an OFF interval.
- Phase 3 audit item 2 is **Won't fix (unnecessary)**: the 10 ms periodic sampling implementation was reverted because the adjustment rarely changes. A held ON retains its duty until the next ON assertion. Changing the PWM control does not require a reset and does not change the logical signal or D3/D7 mapping.
- A7 tied to +5 V remains full output; a voltage divider remains adjustable at subsequent ON assertions. Retain the existing useful startup warning when the initial duty is below full scale. A floating A7 cannot reliably be distinguished from a varying voltage divider by firmware; do not invent an automatic detection or assume a floating input is safe/full scale.

These filtering values are tuning parameters, not requirements to change the existing hardware. Measure conversion overhead, steady-position stability and adjustment at the next ON assertion on the Nano.

## 5. Status and D7 follower arbitration

### 5.1 Follower policy

F is the existing EEPROM-backed boolean, default false on an unused bank. Read it without rewriting the bank. `>0` / `>1` and valid radio FOLLOWER operations update F, reconcile D7 immediately and persist the existing four-byte field (changed bytes only). A master sends the new absolute setting once as before. Do not restart playback or exit manual merely because F changed.

Use F consistently in playback, local key, serial manual and remote manual modes. Entering or leaving manual mode does not change F, send a FOLLOWER transmission or write the follower setting to EEPROM. A valid follower setting change takes effect immediately, including during local key operation.

If an error pattern is designated to drive D7, its current level overrides the follower for the entire active pattern, including its LOW phase. When the error clears, recalculate D7 from the *current* S and F; never restore a saved obsolete pin value. When no D7 status override is active, D7 = S and F. As an optional improvement (FR-14), mirror the successful-radio startup blink on D7 independently of F; ordinary invalid-character blinks on D2 do not interrupt the D7 follower.

### 5.2 Status patterns

Preserve the documented visible indications where applicable and use explicit reason/priority rather than unrelated GPIO writes. Agreed policy:

| Indication | D2 pattern | Override D7? | Lifetime / clearing |
|------------|------------|--------------|---------------------|
| Unsupported D4 LOW / D8 LOW configuration | Solid HIGH | Yes | Until reset into a supported configuration. |
| Enabled radio missing, failed initialization, confirmed hardware failure or genuinely invalid initialized EEPROM data | 250 ms HIGH, 250 ms LOW, repeating | Yes | Until the user investigates and resets the device. No automatic reinitialization or EEPROM repair. |
| Successful radio initialization | Master: one 100 ms blink; slave: two 100 ms blinks separated by 100 ms | Yes (optional, FR-14) | Finite; D7 mirrors D2 on both HIGH and LOW phases, regardless of F. Restore current follower mapping afterward; radio-disabled configurations have no radio-start blink. |
| Rejected/invalid radio traffic (existing invalid-packet indication) | One 1000 ms blink | Yes | Finite; no primary output change for unrelated invalid frames. |
| Failed/incomplete active message reception | One 1000 ms blink | Yes | Finite indication; PAUSED state persists independently until explicit recovery. |
| Remote manual-control timeout | One 1000 ms blink | Yes | Finite; PAUSED state persists independently until explicit recovery as specified in RADIO.md. |
| Invalid encoded character | One T-duration blink; serial `*` diagnostic | No | Finite; playback has the nominal OFF phase specified in PLAYBACK.md. |
| No indication | LOW | No | Normal follower mapping. |

Agreed priority, highest first: persistent faults (unsupported configuration, confirmed radio hardware fault or genuinely invalid initialized EEPROM); communication errors (rejected packets, failed/incomplete message reception or remote manual-control timeout); informational indications (startup or invalid encoded character). Persistent faults and communication errors override D7; invalid-character indications use D2 only. The optional FR-14 startup indication also overrides D7, at informational priority, without affecting the primary signal or inverse output. Suppress lower-priority events while a higher-priority condition is active and coalesce repeated communication errors into the active one-second indication without retriggering it. Do not queue old blinks. Higher-priority transitions may truncate a blink. Persistent faults remain indicated until physical reset. Report the specific cause of each latched FAULT once on the serial console upon entry; do not repeatedly flood the console. Normal primary waveform timing and recovery are independent of status generation; the end of an indication never determines whether playback resumes.

Implement the finite/repeating blink using GPIOUtils `PulseGenerator` (logical state only, no GPIO ownership) or a small `OneShotEvent`-based status state machine for an isolated pulse. Use `set_periods()`, `trigger(n)` for finite patterns, `start()` for continuous blinking, `update()` and `state()` for service, and `stop()` on cancellation. Track pattern ownership explicitly, including completion on the last falling edge; initialize idle and never retrigger on every service call. Avoid a `TimedOutput` that writes D7 independently. If a persistent pattern overrides D7, both HIGH and LOW must be explicitly applied. Durations and deadlines use unsigned millisecond arithmetic; keep signed-delta scheduling horizons below half the counter range.

## 6. Local manual control

### 6.1 Code-key sampling and entry

Use one GPIOUtils `Debounce` instance for D6 with explicit INPUT_PULLUP and an agreed initial 5 ms software debounce (validate with the existing optional capacitor and auxiliary controller). It is the only object configuring/reading this digital input. Call `begin()` early in setup; it initializes the stable level from the pin. Use that level for startup-held key detection; do not wait for a synthetic falling edge. Call `read()` once per normal service and consume `fell()` (press) / `rose()` (release) immediately; another read resets the edge flags. The debounced level HIGH means released, LOW means pressed.

- A stable physical press edge (logical rising edge, D6 falling edge) outside the editor or FAULT enters LOCAL_KEY immediately, cancels playback (including a pending resume) or supersedes the older mode/transfer, and asserts the logical signal. A continuously held key cannot enter the mode again. No extra long-press detection, polling delay, double press or wait for completion of the old character.
- In LOCAL_KEY, every stable key transition updates S. A release deasserts immediately after debounce but retains LOCAL_KEY, including long periods of silence. Do not restart playback on release.
- In master mode, entering LOCAL_KEY or each subsequent state change submits the current absolute manual state. Standalone changes locally only. Slave local key control never causes radio transmission.
- A key held at startup enters LOCAL_KEY as soon as the device is configured and able to drive output; the local output follows the actual debounced key level immediately (including ON if held). No special startup-pulse suppression is required. Sample D6 as early as possible, latch startup manual-mode intent and reinitialize the debouncer from the actual pin when normal service begins. If the key was held when Debounce first began but is released before normal servicing, retain the startup manual-mode selection with S=0 rather than replaying a stale ON. If the bootloader never exposes the initial low level to the sketch, the first stable press during normal operation still enters LOCAL_KEY. No guarantee of sampling a pulse entirely within reset/bootloader time.

No manual-mode EEPROM state is necessary. Retain the auxiliary controller's reset/hold/release procedure and support regular key toggles without changes to aux/aux.ino.

### 6.2 Serial control, exit and key rearming

| Action on master/standalone | Agreed mode transition |
|-----------------------------|--------------------------|
| Valid `^0` | Cancel playback (including pending resume), take LOCAL_SERIAL ownership with S=0. |
| Valid `^1` | Cancel playback (including pending resume), take LOCAL_SERIAL ownership with S=1. |
| Partial or invalid command while LOCAL_KEY or LOCAL_SERIAL | No mode/output effect; collect and validate the complete line as specified in SERIAL.md. |
| Valid `^` | Release manual ownership, turn output OFF, wait the full configured P, then resume from the committed message's beginning and synchronize in master mode (section 6.3). |
| New message entry / explicit top-level clear | Leave manual ownership; stop local output; begin exclusive edit or clear. Do not transmit on editor entry or while editing; a valid commit (including explicit clear) sends the message in master mode. Resume only on valid commit, idle if empty. |
| Valid `*s` or `*p` while LOCAL_KEY or LOCAL_SERIAL | Update RAM and EEPROM and send the absolute setting once in master mode. Retain manual ownership and the current key/serial signal; do not force OFF or restart playback on account of the setting change. |
| Valid `*s` or `*p` in PLAYBACK (including a repeat/restart pause) | Cancel the old waveform, update RAM and EEPROM, then wait the full resulting inter-message pause P while OFF and restart the stored message from the beginning. Use the non-blocking playback timer. |
| Valid timing change while PAUSED | Update RAM and EEPROM; remain paused. |
| Valid follower change | Update the configured follower without changing ownership or restarting playback. |

On the transmitter, do not exit key-driven control merely because USB bytes arrive. Continue key sampling and manual output throughout top-level line collection and validation, until entry into the exclusive editor. Leave manual ownership only for a mode-changing action (including the start of a new message edit). Where leaving manual control requires a remote OFF, send it promptly in master mode and stop the retired manual refresh; a valid `^1` or `^0` instead establishes the new explicit manual state. Entering the local editor is an explicit exception: stop local output and cancel refresh without transmitting any packet, including OFF. Neither a timing/follower setting command nor partial or invalid command input exits a key session.

Agreed edge-triggered entry: a valid serial mode-changing action wins over a simultaneous local key-entry request, regardless of the key's physical level. Only a new debounced logical rising edge can enter LOCAL_KEY; a release does not change mode and a held level cannot re-enter it. No separate held-key inhibition or rearming state is required. A subsequent deliberate press may take over LOCAL_SERIAL. During exclusive editing, do not poll the code key or buffer key events; manual keying is impossible. On leaving the editor, reinitialize the debouncer from the actual pin level without treating that initial level as a key press. A valid message commit resumes playback independently of the current key level; only a subsequent debounced press can enter manual-key mode. Do not replay transitions during editing.

On a slave, local manual-key mode can exit only by physical reset. Ignore all incoming radio traffic and do not use diagnostic USB input as a mode exit. The slave does not implement the master command grammar. See section 7.3.

### 6.3 Resume pause

The former 6T OFF guard on explicit `^` is removed. On master/standalone, explicitly resuming a nonempty committed message uses the configured inter-message pause P, just like a timing-change restart. Deassert immediately, cancel manual refresh and any older transmission, and enter the playback engine's existing MESSAGE_PAUSE state with the validated timing snapshot. If a remote manual ON was being controlled, request OFF promptly before waiting. In master mode retain one pending synchronization request; when P expires, start the single message transaction and resume local playback from the beginning without waiting for delivery confirmation. A receiving slave resumes on successful commit, without adding a second pause or changing any settings. An independently playing slave does not receive the synchronization until the master's pause expires. No additional radio command, pause timer or application output mode is needed. For an empty message, synchronize the explicit empty transaction immediately and remain OFF.

A new mode-changing action or key takeover cancels the pending resume and synchronization immediately. Normal key sampling, radio and serial service continue throughout the pause. A repeated valid `^` replaces the pending resume with a new full P. A timing change accepted during this pause resets the playback timer for the full resulting P after saving, preserving the one pending synchronization request unless a mode-changing action cancels it. The pause uses the ordinary timing validator and existing playback timer; no blocking delay.

## 7. Remote manual control and arbitration

### 7.1 Master behavior

Manual ownership is a local state, not a mirror of the radio link's transmission status. In master manual mode send an immediate absolute MANUAL_SET for an accepted transition, then refresh the current state while the manual owner remains active. Follow RADIO.md's agreed initial 100 ms refresh interval, agreed 60-second (60,000 ms) remote manual-control timeout on the slave and packet/mode validation rules; do not introduce acknowledgments or retransmission of lost messages/settings. An unchanged deliberate `^0` or `^1` can be sent again as another independent SET.

Cancel refresh when leaving manual control. A key session's exit sends OFF where required as above, except when entering the local editor. Editor entry and editing send no packets (including OFF or refresh); only the local output is inhibited. An autonomously playing slave continues its own waveform. If the slave was remotely asserted ON, its one-minute remote manual-control timeout forces OFF one minute after the last eligible ON update. A subsequent message synchronization or successful new message commit resumes the slave if received. No missed events are buffered during the edit. Use the transport's latest-state mailbox; a pending OFF supersedes stale ON and preempts ordinary traffic. A payload already in flight cannot be recalled. Never require the local key or serial handler to wait for TX completion.

Start/stop the refresh timer explicitly on manual ownership transitions. Use PeriodicTimer with positive interval and bounded late-service handling (one current-state refresh when due, not a burst; `expired()` / `reset()` is suitable). Do not reset the timer on every pass or keep sending after ownership has changed. No radio refresh in standalone or slave roles.

### 7.2 Slave behavior and remote manual-control timeout

RADIO.md defines the wire format and remote manual-control timeout policy. Manual Control owns the timeout state, with an explicit active flag and current remote state; no session, sequence or historical command tracking. Use GPIOUtils `SoftWatchdog(60000UL)` for the agreed one-minute timeout: `begin()` on accepted remote ON entry, `kick()` on an eligible received ON update, and check `expired()` on every normal service when armed. Arm only while the remote logical signal is ON. An accepted OFF disarms the timer; the watchdog does not reset the MCU and has no independent disarm API, so clear the active flag on OFF or cancellation. A missed OFF and absence of further eligible ON updates therefore force the remote signal to 0 after 60,000 ms since the last accepted ON update; eligible ON updates can sustain deliberate ON indefinitely.

| Event (valid unless noted) | Result when remote control is eligible |
|-------------------------------------|-----------------------------------------|
| MANUAL_SET OFF | Cancel playback/active assembly, enter REMOTE_MANUAL OFF and disarm the timeout. |
| MANUAL_SET ON | Cancel playback/active assembly, enter/update REMOTE_MANUAL ON and start/reset the timeout, only if not inhibited by fault or local ownership. |
| MANUAL_REFRESH ON | Maintain an already eligible REMOTE_MANUAL ON and reset the timeout; never assert from OFF, idle, playback, PAUSED or fault. |
| MANUAL_REFRESH OFF | Recover a missed OFF and establish eligible REMOTE_MANUAL OFF according to RADIO.md mode precedence; disarm the timeout. |
| Unrelated/invalid packet | No manual ownership or timeout reset. |
| Remote manual-control timeout (60,000 ms) | Force signal OFF, invalidate remote ON, enter PAUSED and issue a bounded diagnostic/status event. |
| Accepted message BEGIN | Invalidate old remote manual ownership and deassert; stage message. |
| Valid complete message | Release old remote owner, disarm the timeout and resume committed playback (idle if empty), subject to local-key precedence. |
| Failed/incomplete active message | Discard staging, retain committed text, enter PAUSED OFF; never restore old remote ON or waveform. |

Valid repeated manual SET and eligible refresh packets are independent operations and are accepted; there is no historical duplicate filter.

After a remote manual-control timeout, remain OFF until an eligible explicit mode change, such as a valid explicit MANUAL_SET ON or a successful deliberate message resume, as specified by RADIO.md. No intervening OFF is required and no separate timeout recovery latch is needed. An ON refresh never restores a lost assertion. Check for timeout before accepting further ON traffic, even when messages are queued; a late refresh must not restore a timed-out assertion. The timer is disarmed for remote OFF, autonomous playback, locally driven manual state or ordinary master/standalone output. Radio initialization/recovery does not implicitly recreate an old manual command.

### 7.3 Local slave key precedence (agreed)

On a slave, a local key press or startup-held key takes exclusive local manual ownership. Deassert and cancel any prior remote manual state and disarm its timeout; discard incomplete message staging without changing the committed message or EEPROM. In LOCAL_KEY the output follows the debounced local key directly, including ON at startup if still held. Release deasserts the output but does not leave LOCAL_KEY.

Leave the radio configured as a receiver and ignore all incoming radio traffic while the slave is in LOCAL_KEY. Do not disable or reconfigure the radio, parse or apply received messages/settings/manual commands, buffer packets for later use, or generate communication-error indications for ignored traffic. No radio operation or serial byte can override or exit this mode. Only physical reset restores normal operation if the key is released at startup. Global persistent faults still inhibit all output.

## 8. Cooperative service and fault behavior

### 8.1 Priority and ordering

Do not build competing GPIO state machines. The application resolves the events for the current iteration and updates the effective output at the point of each accepted transition. The following rules define precedence (not an unbounded event queue):

1. Force OFF for a global configuration/hardware/EEPROM fault, a current-owner failsafe or an accepted interruption that requires OFF. Invalidate stale timer output requests. Check the remote manual-control timeout before a new remote ON; a global stop inhibits all owners, a remote manual-control timeout only revokes remote ownership.
2. Sample the key and, except in slave LOCAL_KEY or FAULT, drain a bounded radio packet budget; collect complete serial actions using SERIAL.md. On the transmitter apply an explicit serial stop/exit over simultaneous local key entry; only a new press can enter manual-key mode. On a slave a local key press enters reset-only LOCAL_KEY and all radio traffic is ignored. Apply packet validation and active transaction precedence from RADIO.md. Apply an accepted OFF promptly, not after sending diagnostics or another TX frame.
3. Resolve the surviving owner before entering a new playback MARK or applying manual ON. A due old mark transition has no authority after cancellation. An explicit newer mode request may take ownership after an earlier OFF; expiration of the old timer may not.
4. Service the selected playback phase, including MESSAGE_PAUSE for explicit resume, if eligible; apply its physical edge before starting its timer. Advance the bounded radio TX service, periodic refresh, status pattern and diagnostics. Service these during long OFF gaps and held manual ON.
5. Re-evaluate current key, remote manual-control timeout, output inhibition and other timers after a synchronous EEPROM save. On return from the exclusive editor, initialize the key debouncer to the current pin level without generating a press event and resume normal servicing. Do not emit a burst of deferred key transitions, refresh frames, blinks or playback phases.

In normal operation outside the exclusive editor, slave LOCAL_KEY and FAULT, target the existing 2 ms radio-service interval; test and tune instead of assuming exact latency. Separate requested phase duration from cooperative scheduling error. No blocking waits for key release, serial input, RF transactions, PWM changes or status patterns. No need for a general scheduler, concurrency during rare edits, or interrupt-driven output arbitration.

A valid timing change during playback stops the old waveform at any point, updates RAM and EEPROM, and starts a full new inter-message pause P after the save before restarting the message (PLAYBACK.md). During transmitter/remote manual mode update the settings without changing ownership or forcing the manual signal OFF solely because of the timing command. A slave in LOCAL_KEY ignores all received setting commands. Continue normal key/serial state and remote manual-control timeout handling. A follower change must not restart the playback cursor. Synchronous setting saves are short, explicit exceptions to the normal service budget; measure their maximum latency, do not deliberately extend an ON by waiting for a save, and re-evaluate the remote manual-control timeout and owner immediately afterward. Respect the remote manual-control timeout and other existing fault conditions during/after a save; do not restore a stale remote assertion. For local manual keying, there is no deliberate output interruption solely for a timing save; sample the current key again afterward. Full message saves take place with output stopped. No asynchronous EEPROM queue is required.

### 8.2 Startup, faults and recovery

Establish logical OFF early in setup: preload D5 LOW, D3 HIGH, D7 LOW and D2 LOW before setting the output directions, using the existing compatible GPIO assignments. Do not start playback, a held serial state or remote manual ON before pin setup and configuration validation. Initialize key/ADC conditioners, sample role/bank jumpers and validate configuration; read and validate the selected existing bank before initializing the optional radio. Invalid initialized EEPROM or unsupported configuration prevents normal initialization and output. The existing blocking startup blink is sufficient once the radio is confirmed. For optional FR-14, drive D7 with the same startup pattern as D2, then restore the normal follower mapping; do not change D5, D3 or the persisted follower setting. A supported standalone needs no radio. The unsupported D4 LOW/D8 LOW combination remains OFF with solid-red status; do not loop indefinitely on the error.

For an unsupported configuration, a radio-required configuration with failed initialization or confirmed operating radio hardware failure, or genuinely invalid initialized EEPROM data, enter latched FAULT: stop signal output, disarm the remote manual-control timeout, invalidate pending radio operations, report the specific cause (including the offending EEPROM field where relevant) once on the serial console and indicate the fault continuously. Do not attempt automatic link reinitialization, retry initialization, substitute EEPROM defaults or repair stored values; physical user attention and reset are required. Keep the cooperative status/diagnostic service running, but do not resume playback or manual output, perform further RF operations or write EEPROM until reset. Distinguish actual radio hardware failure from loss of ordinary incoming traffic or a recoverable local TX failure with otherwise working hardware. After physical reset, attempt normal initialization once and, on success, follow the normal startup key/playback policy. Reset is a nondestructive user action: it never requests erasure, reinitialization or modification of previously stored messages/settings. It discards only volatile state and uncommitted staging and does not broadcast stored messages/settings automatically or restore a manual latch. A held startup key is an active present manual input, not restored state. See the existing interrupted-EEPROM-write limitation in V7.md.

A malformed unrelated radio packet or invalid character is a status event, not itself a global stop. A failed active reception pauses output as required by RADIO.md. A remote manual-control timeout only revokes the remote owner, and is not an automatic playback resume. Clearing any status reason never grants output ownership or changes the stored message/follower.

This is the logical safe state of the firmware, not an assurance about external circuitry, reset-time high impedance, MCU lockup, loss of power or a transistor/load fault. No wiring change is required for v7; do not claim that software replaces appropriate external hardware protection.

## 9. Verification plan

### 9.1 Deterministic logic tests

Use a mock clock, GPIO trace and synthetic application events. Test the output mapping independently from key/remote manual-control timeout arbitration and then together. No real-time sleeps in the logic tests.

| Area | Cases |
|------|-------|
| Output mapping | All logical states, digital/PWM builds, Q=0/1/127/254/255, F enabled/disabled; D3 logical inverse and D7 digital; OFF cancels D5 PWM; no extra edge from redundant service. |
| Duty sampling | Initial sample before ON, unchanged/changed ADC values, deadband, endpoint snap, 10-bit to 8-bit scaling; adjustment applied at the next ON assertion; no sampling while OFF or held ON; no A7 read or digital configuration on Uno/no-PWM. |
| Follower | Enable/disable while ON/OFF, consistent configured follower behavior in all signal modes, settings changes while transmitter locally keying, ignored settings while slave locally keying, no change to F on manual entry/exit, error pattern including LOW phase overrides and restores current mapping; no follower EEPROM write or FOLLOWER radio operation just from manual mode transitions. |
| Status | Startup master/slave patterns and radio-disabled silence; for optional FR-14, identical D2/D7 pulses with follower enabled and disabled, no change to D5/D3 or saved F, and normal mapping restored after the final pulse; continuous radio/EEPROM and solid jumper faults with specific console diagnostic once per FAULT entry; invalid-character T blink; one-second packet error, partial receive and remote manual-control timeout indications on D2/D7; three-category priority, supersession, cancellation, overlapping reasons, no queue/retrigger or unintended primary transitions, indication ending independently of output recovery. |
| Key | Initial active-low state, held startup, bouncing press/release, short press, release while latched, repeated keying, incomplete/invalid serial input does not exit transmitter key mode, edge-triggered re-entry without a separate held-key gate, editor with no key polling or manual output; commit with key held or released resumes playback, with no deferred transitions or synthetic press. |
| Mode transitions | Cancel playback during mark/space/pause; `^0`, `^1`, repeated same command, explicit `^` full P pause/empty message, key/command supersession, follower/timing settings with transmitter/remote manual or paused owner, ignored settings in slave LOCAL_KEY, partial/invalid input without key-mode exit, full resulting P before restart after timing commands in playback; no stale phase or pending resume reassertion. |
| Master manual | Immediate SET, same-state deliberate resend, absolute refresh, missed service, OFF supersedes pending ON, local output independent of TX success, no transmission (including OFF or refresh) on editor entry or during editing, no refresh on resume pause/exit, no radio operation in standalone. |
| Slave manual | Valid repeated SET and eligible refresh, lost ON/OFF, one-minute timeout boundary with pending late refresh, deliberate sustained ON with eligible refreshes, accepted OFF disarms timeout, valid explicit SET ON or deliberate message resume without an intervening OFF, independent resets, no transmission, local key takes over and aborts assembly, all radio traffic and serial exit ignored regardless of key position until physical reset, incomplete receive retains prior text and pauses. |
| Timing/faults | millis rollover for key debounce, duty period, resume pause, status and remote manual-control timeout; delayed service without catch-up bursts, fault during ON, confirmed fault latched until physical reset (no reinitialization), successful startup after reset, invalid config and EEPROM faults with cause diagnostics/no repair, remote manual-control timeout check after synchronous save. |
| Persistence | Exact legacy follower field, no writes on manual entry/exit/duty/timeout/fault or reset/settings load of an initialized bank, no unexpected changes to message/timing or neighboring bytes, all four banks. |

### 9.2 Hardware verification

1. Compile on classic Nano and Uno using GPIOUtils 2.4.4 and RF24 1.4.7; also Nano with `MORSER24_NO_PWM`. Check flash/static RAM and stack headroom in the whole sketch.
2. Scope or logic-analyze D5/D3/D7/D2 from reset through playback, manual ON/OFF, rapid mode changes and fault recovery. Measure output latch/initialization behavior and no GPIO mode conflict with the radio. Verify D5 real PWM duty at ADC endpoints and representative intermediate duty; move the divider during a long manual ON, verify that duty remains stable, then release and reassert to observe the new duty.
3. Operate the actual D6 switch with existing optional debouncing hardware, and run the unchanged auxiliary sketch plus reset wiring. Measure press/release-to-output delay, reliable detection of short key pulses, startup-held behavior including bootloader timing, and sustained AUX traffic. Select the smallest effective software debounce based on these tests.
4. With master and slave, run a key waveform, deliberately miss ON/OFF, interrupt radio during ON, observe OFF after one minute without eligible ON updates and explicit recovery; confirm accepted OFF ends timeout monitoring and a held remote ON with eligible updates continues. Verify the slave remains receive-only, master local key timing is not blocked by RF, absent master does not stop ordinary autonomous playback, and a local slave key session ignores every command/transaction and settings update (also when key released) without disabling the radio and exits only after reset with key released. Enter the master editor while the slave is playing a different message at a different speed; verify no RF transmission and uninterrupted slave playback until a successful commit. Repeat from remote manual ON and verify no OFF packet is sent and normal one-minute timeout occurs if editing continues.
5. Exercise follower/status behavior with the existing buzzer or LED connected to D7 (including disabled follower, active error and error clear while logical ON). Verify manual-key monitoring is active only when the follower is enabled (apart from status indications), and verify the persistent setting across reset and bank selection.
6. Test serial manual commands and explicit mode-changing exit, full-P ^ resume, edit interruption/error/commit, settings changes, playback cancel and radio receive failure; verify latency under simultaneous radio/USB/ADC/status load, excluding the agreed rare blocking edits and save intervals. Measure EEPROM save latency separately.
7. Test absent/failed radio at startup, confirmed hardware failure during operation, unsupported jumper configuration and invalid initialized EEPROM. Verify D2/D7 diagnostics and a specific serial report upon FAULT entry, inhibited signal, no automatic reinitialization, EEPROM repair or return to playback even if the cause is resolved before reset. Attend to the hardware, press reset and verify normal startup with the unchanged stored message and settings. Separately inject transient communication/TX errors and verify ordinary recovery without reinitialization or stale manual ON. Do not claim output behavior during reset or power loss beyond observations on the actual supported hardware.

## 10. Agreed decisions

1. **Agreed:** No special follower override in LOCAL_KEY. The user enables the follower explicitly with `>1` for audible monitoring of manual keying, including from another room. Use that setting consistently in all signal modes; entering or leaving manual mode does not change it.
2. **Agreed:** A valid timing command during manual keying updates RAM and EEPROM without exiting manual mode or forcing the signal OFF. During normal playback, interrupt, save, wait the full resulting P and restart from the beginning. The transmitter therefore collects complete commands without exiting key mode on the first byte. Explicit mode-changing actions exit transmitter key mode regardless of key level; only a new logical rising edge can re-enter, with no separate gate. Editor mode ignores the key and sends nothing until commit. Slave local key mode ignores all radio traffic and serial exits, follows the local key directly (including a startup-held key), and exits only by physical reset.
3. **Agreed:** Remove the legacy 6T resume guard. Explicit ^ uses the existing inter-message pause P on master/standalone before synchronization and local playback. No additional pause on the receiving slave and no separate timer or mode.
4. **Agreed:** Persistent faults take precedence over one-second communication-error indications, which take precedence over informational indications. Persistent faults and communication errors override D7; invalid-character indications use D2 only. The optional FR-14 amendment also mirrors the successful-radio startup pattern on D7. Status indication is independent of output recovery. A remote manual-control timeout forces OFF and permits recovery by a valid explicit ON or successful deliberate message resume without an intervening OFF; an ON refresh alone cannot restore output. Confirmed radio hardware failure and invalid initialized EEPROM data require physical attention and reset; no automatic reinitialization, defaults substitution or EEPROM repair. Report the nature of every persistent FAULT once on the serial console. Reset is nondestructive for stored messages/settings (V7.md documents the legacy interrupted-write limitation).
5. **Agreed:** Use the proposed starting values (5 ms software debounce, 2 ADC-count deadband and endpoint snap, 10 ms ADC sampling, 100 ms manual-state refresh, and a normal radio-service interval target of at most 2 ms). Adjust these tuning parameters only as needed during hardware testing. Verify the agreed one-minute remote manual-control timeout and auxiliary reset behavior. The starting values are not hardware-tested guarantees.

Suggested implementation order after approval: centralized pin initialization and logical output mapping; duty/follower/status services with deterministic tests; debounced key/manual state and precedence; serial and radio integration, resume pause and remote manual-control timeout; physical verification on existing circuits. Keep the stages independently reviewable.

No firmware, wiring, EEPROM layout, serial command syntax, radio packet format or release version has been changed by this document.
