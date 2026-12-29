# Long Pasta — Spaghetti Code Report

This document tracks tangled control flow and misplaced responsibilities found during the refactoring of morseR24. Findings are recorded as technical debt, not as additional changes to the current extraction step. See [IMPLEMENTATION.md](IMPLEMENTATION.md) for the planned sequence of work.

## Phase 2.5 — ManualControl

Recorded after the ManualControl extraction (`440860f`). All of these findings are pre-existing; the extraction deliberately preserves the existing blocking behavior.

| ID | Finding | Planned resolution |
| --- | --- | --- |
| LP-01 | `displayMessage()` invokes the blocking manual-keying loop from within its own playback loop. When manual keying returns because serial input is available, playback can still execute the entire configured repetition pause before processing the waiting command. If the key was held at exit, the output can remain asserted during that pause. | Steps 2.6 and 2.9 |
| LP-02 | The master checks for manual-mode entry in both `loop_XMIT()` and `displayMessage()`. The slave checks only through `displayMessage()`, so its local key is ignored when playback is disabled or the message is empty. | Phases 3–4 |
| LP-03 | Manual-mode entry is level-triggered rather than edge-triggered, and any available serial byte terminates the manual-keying loop. A held key can cause re-entry. The current active-low key sampling uses blocking 10 ms polling, not software debouncing. The slave's required reset-only exit from local keying is not yet implemented. | Phases 3–4 |
| LP-04 | `loop_XMIT()` intermingles serial command parsing, message editing, playback and radio transmission. | Steps 2.7–2.9 |
| LP-05 | `transmitMessage()` controls playback as well as transmitting messages. `decodeInteger()` is implemented in the transmitter source file even though the receiver uses it. | Step 2.8 |

LP-01 is particularly undesirable: playback and manual keying should be coordinated by the mode controller rather than one blocking operation invoking another.

The remaining behavior changes, including non-blocking operation and the agreed mode-transition rules, are deferred to the appropriate phases. Revisit these findings as the corresponding work is completed.
