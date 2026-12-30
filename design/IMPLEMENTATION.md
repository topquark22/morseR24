# morseR24 v7 — Implementation plan

Status: Phases 1–4 implemented; software audit closed and ten essential hardware checks passed. See [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) for evidence and deferred characterization.
Parent design: [V7.md](V7.md), especially sections 2, 4.1 and 11.
Development branch: `v7`

## 1. Strategy and boundaries

Use a hybrid of functional-requirement-driven work and module-driven extraction. First correct the straightforward functional issues directly in the existing code. Then systematically extract each logical module into its own C++ class and source/header pair, replacing all existing uses of that module's functionality. Keep the existing blocking operation during extraction in Phase 2. In Phase 3, convert the extracted modules to non-blocking operation using GPIOUtils timers and cooperative state machines. Finally, in Phase 4, complete the cross-module behavior and verify it on hardware.

This is neither a wholesale rewrite nor a series of unrelated changes to the legacy architecture. The extraction order follows increasing complexity, adjusted for dependencies. At each stage there is one implementation of each responsibility; do not maintain parallel legacy and v7 implementations of the same functionality.

Keep the three primary requirements throughout development:

- **HW-01:** No wiring changes. Preserve the supported pin assignments, role/channel/bank/power jumpers and auxiliary controller.
- **SER-01:** No changes to valid USB text input, command syntax, units or message-entry workflow, subject to the agreed explicit line-ending requirement.
- **EE-01:** No EEPROM layout changes, reinitialization of valid existing banks, migration or additional metadata.

Retain the agreed design decisions in [V7.md](V7.md), [PLAYBACK.md](PLAYBACK.md), [RADIO.md](RADIO.md), [SERIAL.md](SERIAL.md) and [OUTPUT.md](OUTPUT.md). Use GPIOUtils 2.4.4 or later and RF24 1.4.7 or later; verify the minimum versions.

Work on `v7`, preserving `main` and its existing firmware. Do not create a release tag or bump a release version during these implementation stages without separate authorization.

## 2. Prerequisite: establish a baseline

Before the first code change in Phase 1:

- Compile the current sketch on classic Nano (including PWM-enabled and no-PWM configurations) and classic Uno with reproducible toolchain and library versions.
- Record the flash and static SRAM usage and any existing compilation failures or warnings.
- Identify baseline behaviors and existing defects from the audit. Capture representative encoded waveforms, console operations and EEPROM records for regression tests where practical.
- Establish a small deterministic test harness for pure logic; defer hardware-dependent verification to the physical circuits. Do not claim that compilation alone verifies runtime behavior.

If an existing failure prevents obtaining the baseline, isolate it and record it; address it as a separate, reviewable prerequisite rather than silently conflating it with a class extraction.

## 3. Phase 1 — Low-hanging functional improvements

Make narrowly scoped corrections directly to the existing source files. Preserve the current file organization and working legacy paths until their responsibilities are extracted in Phase 2. Do not undertake the new radio framing, complete non-blocking playback/serial state machines or a general-purpose scheduler in this phase.

The following list is the proposed execution order. Check existing behavior before changing it; requirements already satisfied need verification, not unnecessary edits.

| Step | Requirement | Scope | Initial acceptance checks |
|------|-------------|-------|---------------------------|
| 1.1 | FR-01 | Verify supported roles, configuration constants, channel base 40, jumper assignments and radio-disabled standalone operation. Correct only remaining straightforward configuration defects. | Existing master/slave/standalone role configurations; Nano and Uno compilation; no RF-NANO alternate pinout or wiring changes. |
| 1.2 | FR-04 | Correct bounded EEPROM reads and other localized persistence defects; retain all four banks, exact offsets, field encodings and legacy full-area read behavior. Keep rare writes synchronous and changed-byte-only. | Valid existing bank loads without writing; empty, normal, 239-byte and valid legacy 240-byte messages; no access to adjacent settings or other banks. |
| 1.3 | FR-05 | Add common checked numeric parsing and timing validation in the existing paths; validate serial, radio and persisted timings against the runtime-safety bounds. Avoid AVR signed-int narrowing and unchecked multiplication. | Independent T and P >= 1 ms; T <= UINT32_MAX / 12 and P <= UINT32_MAX; overflow and out-of-range values rejected without state/save/TX effects; otherwise usable legacy values retained. |
| 1.4 | FR-07 | Fix straightforward output mapping, follower and ADC/PWM issues without introducing a full output arbitration architecture yet. Respect GPIOUtils 2.4.4 and the analog-only A7 pin on supported Nano hardware. | D5 logical signal/PWM, D3 logical inverse, D7 follower, A7 endpoints and scaling, digital Uno/no-PWM build. |
| 1.5 | FR-10 | Improve existing startup checks and persistent fault handling where straightforward: unsupported configuration, missing/failed required radio, genuinely invalid initialized EEPROM. Report the specific cause on the console, inhibit output, preserve data and require manual investigation/reset; no automatic recovery. | Fault diagnostics, output inhibited, no automatic radio retry or default substitution/repair of initialized EEPROM; normal unused-bank initialization unchanged. |
| 1.6 | FR-13 | Correct international Morse spacing in the existing encoding path and implement the agreed leading, repeated, trailing and mixed-mode space rules. Preserve custom encodings; no chess-mode comma. | T within characters, 3T between letters and 7T between words; repeated/edge/mixed-mode spaces as in PLAYBACK.md; custom-mode regression cases. |

FR-04, FR-07 and FR-10 are not necessarily complete at the end of this phase. In particular, centralized output ownership, non-blocking status indications, error arbitration and full EEPROM compatibility testing belong to the later phases. FR-05 must ultimately cover both the new serial and radio parsers. Do not add a temporary protocol or new mode framework merely to declare a requirement implemented.

If a seemingly small change proves inseparable from a substantial architecture change, defer that part to the relevant extraction rather than creating disposable infrastructure.

Keep each localized improvement in a separate commit. Compile and run the applicable tests before proceeding, recording hardware tests still pending.

## 4. Phase 2 — Systematic class extraction

Extract the logical modules from V7.md section 4.1 in ascending order of difficulty, taking dependencies into account. Each class has its own `.h` and `.cpp` files. The class names below are working names; avoid unnecessary wrappers, inheritance hierarchies, dynamic allocation and generic event machinery.

Phase 2 establishes class boundaries and single ownership while retaining the existing blocking operation. Preserve existing GPIOUtils-based debouncing and ADC conditioning, but do not introduce additional non-blocking timers, status patterns or cooperative state machines until Phase 3. Keep the existing radio protocol until Phase 4. Independent correctness changes within an extraction may proceed if explicitly agreed, without conflating them with the non-blocking conversion.

### 4.1 Extraction order

| Step | Logical module / class | Scope |
|------|------------------------|-------|
| 2.1 | Configuration / `Configuration` | Own hardware constants, sampling of role and configuration jumpers, configuration validation and defaults. Migrate all consumers away from scattered configuration globals. FR-01. |
| 2.2 | Message Store / `MessageStore` | Own committed text/settings, shared staging storage, timing/text validation, EEPROM bank addressing and synchronous persistence. Reuse Phase 1 corrections. FR-04, FR-05. |
| 2.3 | Output Controller / `OutputController` | Sole owner of D5, D3, D7 and D2 output writes, PWM duty and follower/status arbitration. Preserve existing GPIOUtils ADC conditioning and blocking status indications; migrate all direct output writes. Defer non-blocking status patterns to Phase 3. FR-07, FR-08. |
| 2.4 | Encoder / `Encoder` | Extract the pure streaming interpretation and mark/gap generation from the blocking display functions. Preserve the agreed spacing and custom encodings; test without GPIO, radio or EEPROM. FR-02 (encoding), FR-13. |
| 2.5 | Manual Control / `ManualControl` | Own existing active-low key sampling and local manual state. Adapt current entry/exit call sites, retaining blocking 10 ms polling; defer software debouncing and cooperative key service to Phase 3 and remote manual timeout/refresh integration to Phase 4. FR-06, FR-11. |
| 2.6 | Playback / `PlaybackEngine` | Consume the Encoder's timed logical phases using the existing blocking timing; own playback cursor, cancellation, restart and the configured repetition pause. Replace old display/beep/delay playback paths with the class's blocking implementation; defer phase timers and non-blocking playback to Phase 3. Test standalone first. FR-02. |
| 2.7 | Serial Console / `SerialConsole` | Extract line collection, grammar, checked setting commands, exclusive editor and bounded diagnostic handling, retaining blocking servicing. Use MessageStore and mode/controller interfaces; do not directly manipulate output or radio GPIO. Defer non-blocking servicing to Phase 3. FR-03, serial aspects of FR-10. |
| 2.8 | Radio Transport / `RadioTransport` | Own the RF24 object, existing packet codec/IO and message assembly/transport deadlines; migrate the role-specific radio functions with their existing blocking operation. Defer cooperative transport to Phase 3 and the agreed new protocol and remote manual integration to Phase 4. FR-09, radio aspects of FR-10. |
| 2.9 | Application / Mode Controller / `Application` | Consolidate the residual role-specific orchestration, existing mode transitions, priority, fault ownership and normal loop service, retaining blocking operation. Eliminate the redundant master/slave source split once its responsibilities have been transferred. Defer cooperative scheduling to Phase 3 and cross-module behavior changes to Phase 4. FR-01, FR-06, FR-10 and coordination of the other requirements. |

Use static or otherwise bounded storage suitable for the ATmega328P. Class extraction does not mean allocating a second full message buffer, introducing queues of future waveform phases, or assigning every small helper to a new class. Respect the memory budget in V7.md.

### 4.2 Procedure for each extraction

1. Identify the complete legacy responsibility, state and all of its uses (including auxiliary interfaces, if applicable).
2. Define a small class interface consistent with the agreed design and dependencies. Use two-space indentation and same-line opening braces for new C++ code.
3. Add the class in a dedicated header and implementation file, moving the existing functionality and state to its new owner. Retain existing blocking operation, except for existing non-blocking functionality; defer new GPIOUtils-based non-blocking operation to Phase 3.
4. Convert every existing caller to the new class; remove superseded functions, globals and direct accesses. In particular no legacy path should continue to write a pin belonging to OutputController or mutate storage belonging to MessageStore.
5. Compile and run the relevant deterministic and available target tests. Check flash and static SRAM, and document remaining hardware checks.
6. Commit the completed extraction separately. Do not mix unrelated refactoring, behavioral changes or formatting cleanup into its commit; substantial new behavior belongs in the appropriate later phase.

The existing role-oriented files remain only as transitional callers and orchestration. Keep the code compilable between completed extractions. Incomplete v7 functionality may remain explicitly pending; do not claim every v6 behavior is already verified or ship a partially implemented v7 release. A temporary adapter may be used to call a new class from the old orchestration, but it must delegate to that class rather than retain another implementation of the functionality.

As each extraction completes, the role-oriented files should shrink. Ultimately there is one application with a selected runtime role, a small Arduino `setup()`/`loop()` skeleton and the logical classes.

## 5. Phase 3 — Non-blocking operation

With the class extractions complete and regression-tested, convert the existing blocking operation into cooperative, non-blocking service. Use the agreed GPIOUtils timing primitives where appropriate; retain existing debouncing and ADC conditioning. Each component should retain ownership of its own state and timing, with Application coordinating service calls. Do not introduce a general-purpose scheduler, dynamic allocation, or queues of future waveform phases.

Retain the existing radio packet format and valid user-facing behavior during this phase. Eliminate blocking only where useful background work needs to continue. Keep startup indications, the exclusive serial message editor (with local logical output OFF and no radio transmissions while editing), rare EEPROM writes, occasional console diagnostics and whole-message transmission synchronous. EEPROM writes remain changed-byte-only. Persistent FAULT indications need not support concurrent normal operation. Do not introduce a state machine solely to remove an intentional wait. Treat bounded library/hardware calls separately from application-level blocking waits; measure single-packet RF24 write latency before deciding whether to change it.

### 5.1 Conversion order

| Step | Component | Scope |
|------|-----------|-------|
| 3.1 | OutputController | Make runtime status indications cooperative, retaining blocking startup blinks and persistent FAULT behavior. Use GPIOUtils OneShotEvent for invalid-character and one-second communication-error indications (Phase 3 audit item 1); coalesce errors, restore the current follower state and preserve fault precedence. Retain A7 sampling on ON assertions; periodic sampling and live duty adjustment during a sustained ON are unnecessary (audit item 2). Verify rollover and output mapping. |
| 3.2 | ManualControl | Convert blocking local keying and polling to cooperative debounced key service. Keep existing role behavior; integrate new remote timeout/refresh policy in Phase 4. |
| 3.3 | PlaybackEngine | Schedule individual Encoder marks and gaps and the repetition pause with non-blocking phase timing. Support cancellation and restart without blocking other services. Preserve waveform timing and whitespace rules. |
| 3.4 | SerialConsole | Completed in 3.3 and reviewed in 3.4: collect ordinary commands cooperatively and make playback-character logging best-effort. Keep the exclusive blocking editor and occasional synchronous diagnostics. Preserve serial grammar and editor semantics. |
| 3.5 | RadioTransport | Packet dispatch is already independent of the playback cursor. Whole-message transmission is intentionally synchronous, including its existing 100 ms inter-packet waits (unnecessary to convert). Retain legacy receive assembly and rollback; recommend deferring cooperative receive deadlines to Phase 4 with the new framing (audit item 4). Measure single-packet RF24 write latency on working hardware before changing the link driver (audit item 5). Preserve one-way operation. |
| 3.6 | Application | Complete the cooperative service integration advanced to 3.3. Remove the legacy idle-iteration playback gate so ordinary complete or rejected commands cannot indefinitely defer starting an idle message (audit item 3). Verify responsiveness, timing rollover and cancellation during ordinary concurrent activities, excluding agreed synchronous operations. |

Convert and test one component at a time, keeping the sketch compilable between steps. Recheck the prior waveform, serial, radio and EEPROM regression cases as applicable; measure flash, SRAM, timing and service latency on the target hardware. The retained synchronous operations above are intentional exceptions, not evidence of unfinished refactoring. Do not introduce the new radio protocol or expand mode-transition behavior merely to complete the non-blocking conversion.

### 5.2 Phase 3 final audit closure

- Item 1 — One-second communication-error indication: implemented using GPIOUtils OneShotEvent; host tests cover expiration, rollover, coalescing and persistent fault precedence. Physical verification remains pending.
- Item 2 — Periodic A7 sampling and live PWM adjustment: **Won't fix (unnecessary)**. Reverted the 10 ms GPIOUtils PeriodicTimer implementation; the adjustment rarely changes. Retain the existing ADC conditioning and sample on each ON assertion. A changed setting takes effect at the next assertion rather than during a sustained ON. Physical PWM verification remains pending.
- Item 3 — Remove unnecessary idle-playback gating: implemented. Removed the post-editor flag and the complete-command gate; service PlaybackEngine after bounded console processing, relying on its existing enabled/message checks. Playback begins on the same iteration as an editor commit after publication, without changing manual, pause/resume, or fault policy. Host verification covers continuous valid and rejected commands; physical service latency remains pending.
- Item 4 — Blocking legacy message reception: recommended for deferral until Phase 4; no change to the legacy packet format.
- Item 5 — Single-packet RF24 write latency: hardware verification pending; do not introduce an unverified asynchronous driver.
- Item 6 — Reconcile the implementation plan and LONG_PASTA.md with the deliberate blocking exceptions and audit decisions; the plan is updated here.

Run the regression harness after each fix and preserve the unresolved hardware verification and mode-policy work in the audit backlog. Do not mark unimplemented or unverified work complete.

## 6. Phase 4 — Integration and verification

Complete behavior that depends on multiple extracted classes. Implement and verify the exact agreed v7 one-way radio protocol: 32-byte static packets with a two-byte header, 29 text bytes per DATA fragment, BEGIN/END and whole-message CRC, no session/sequence history or acknowledgments. Integrate the one-minute remote manual-control timeout and the agreed manual refresh behavior, including the distinction between explicit commands and refreshes. The slave never transmits.

Integrate all mode transitions and priorities from the design: local editor affects the transmitter only and ignores the key and radio until commit; normal playback on each device is independent; ^ synchronizes only the message; transmitter manual entry is edge-triggered; slave local keying ignores radio traffic until physical reset without disabling the receiver; incomplete reception retains committed text and pauses output; persistent FAULT reports the cause on the console and requires investigation/reset.

See [PHASE4_PLAN.md](PHASE4_PLAN.md) for the detailed sequence. Step 4.1
(Application / ManualControl) is implemented: debounced edge-triggered entry,
accepted-command priority, explicit mode ownership, editor key rebaselining,
startup-held intent and reset-only slave local-key mode. Keep the legacy
protocol and blocking receive in 4.1; step 4.3 replaces receive assembly and
step 4.4 adds remote manual OFF/refresh/timeout. The user verified local
slave key takeover, ignored radio messages and reset-only exit on hardware;
other physical verification remains outstanding. Host regression evidence
is recorded in the detailed plan.

Step 4.2 (RadioProtocol) implements the v7 frame codec independently of
RadioTransport: typed 32-byte frames, explicit little-endian serialization,
bounded fragment arithmetic, zero padding, control validation and a portable
table-free CRC-16/CCITT-FALSE. Host tests exercise the same CRC implementation
intended for all target platforms; no AVR-specific library, lookup table or
additional packet buffer is required. No transport behavior changed in 4.2.

Step 4.3 (RadioTransport) integrates the codec on both devices. Keep master
message sends synchronous, with a 10 ms delay between frames (no delay after
END); abort on the first local TX failure, with no automatic retransmission.
The slave services at most one frame per loop and uses a GPIOUtils OneShotEvent
for the 1000 ms inactivity deadline. BEGIN stops the old output; only a complete,
ordered, CRC-valid transaction commits the existing staging buffer. Local
key takeover and explicit manual SET cancel reception. No EEPROM layout,
jumper or serial changes. Phase 1 audit item 2 and Phase 3 audit item 4 are
resolved in code; the user reports successful v7 radio communication on
the actual devices. Full loss/recovery and timing verification remain
outstanding. Both peers must run the v7 protocol. Single-packet RF24 write
latency and 10 ms pacing still require measurement on hardware.

Step 4.4 (remote manual control) implements Application-owned GPIOUtils
PeriodicTimer (100 ms) and SoftWatchdog (60,000 ms). Send immediate
MANUAL_SET for explicit commands and debounced key transitions, then report
the current manual state (including OFF) while the master retains manual
ownership. Stop refreshing on resume, edit or fault; a manual assertion
leaving via ^ sends OFF before synchronizing, but editor entry sends nothing.
The slave only renews an already asserted REMOTE_MANUAL ON with an ON
refresh; no automatic reassertion from playback, PAUSED or remote OFF.
Expiry deasserts output and pauses playback without modifying the stored
message or settings. An OFF refresh can recover missed OFF, but does not
cancel an active message transaction or alter an already paused state.
Retain synchronous single-frame RF24 writes pending measured latency; do
not change the wire format, EEPROM, local slave key policy or output mapping.
Host verification covers timeout, refresh and mode priority; physical cadence,
timeout and key latency remain for 4.7.

Step 4.5 implements optional FR-14 (nice to have): directly drive D7 HIGH during each existing successful-radio startup blink on D2 and LOW at its end. Retain the blocking startup pattern (one 100 ms pulse for master, two for slave separated by a 100 ms LOW gap). Normal signal outputs, follower setting, standalone and fault behavior are unchanged. Host regressions verify the pulse traces and output isolation; user verified master and slave startup beeps; pulse-width measurements remain deferred.

Step 4.6 software audit: items 1 (EEPROM utility documentation) and 4 (auxiliary startup example) are Won't fix; item 2 (receive inactivity deadline after the RF read) is fixed with regression tests; items 3 and 6 (README) and 7 (design documentation) are addressed. Item 5 (slave follower diagnostics) is fixed: report accepted follower settings using the existing bounded receive diagnostic helper; regression tests cover both values, same-value resends and full UART buffers. Post-audit slave speed/pause and explicit manual SET diagnostics were made consistent with the follower diagnostics; refresh packets remain silent.

Step 4.7: all ten essential hardware tests passed, including the actual auxiliary controller and remote manual-control refresh/timeout/recovery. The user reported a near-final Nano build of 17,094 bytes flash and 990 bytes static RAM. See [V7_TEST_RESULTS.md](V7_TEST_RESULTS.md) for the final hardware/host results, audit close-out and deferred physical characterization. The final firmware passed all host regressions; unperformed physical tests are not marked passed.

The original verification scope covers all mandatory functional requirements, including FR-12 (auxiliary controller and existing USB workflow), and the non-functional requirements in V7.md. The actual results and remaining characterization are recorded in V7_TEST_RESULTS.md. The detailed plans cover:

- Reproducible Nano and Uno builds with the tested minimum dependencies; actual flash, static SRAM and stack headroom.
- Byte-for-byte EEPROM compatibility across all four valid initialized banks, physical reset and firmware upgrade; no unintended writes, migration or defaults substitution.
- Exact supported serial input, exclusive editor, recovery after invalid entries, 239-byte blank-line commit, numeric bounds and persistence.
- Standalone waveform and manual key timing; follower/PWM and status indications; normal loop/radio-service latency with simultaneous ordinary activities; no application-level blocking in normal playback or radio/control service.
- Delivery loss, invalid/incomplete packets, explicit resending, independent resets, slave local-key ignore behavior, remote manual-control timeout and recovery, and no slave transmission.
- Actual existing circuits, auxiliary controller, supported jumper configurations and radio hardware/EEPROM fault diagnostics.

Tune proposed timing values only as needed based on measured hardware behavior. Separate implementation from verification: a requirement is not fully verified because its code compiles or host tests pass. Record the remaining physical tests explicitly.

## 7. Commit and release discipline

- Keep all work on `v7`; preserve `main` until v7 is tested and the user approves integration.
- Make standalone low-hanging fixes, each module extraction and each non-blocking conversion independently reviewable. Prefer a separate commit per independently testable change.
- Before starting each component or implementation step, identify the next component and its proposed scope, and obtain user approval before making changes.
- Record the requirement IDs, relevant tests/results and any outstanding hardware verification for each stage.
- Keep the agreed hardware, serial and EEPROM constraints throughout; do not silently expand the scope or change the public interface.
- Update README and other user-facing documentation to match verified v7 behavior before release. Do not merge, bump versions or create release tags without separate authorization.

This document records the implementation history, agreed plan and remaining verification; it does not authorize release.
