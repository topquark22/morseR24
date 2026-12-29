#pragma once

class ManualControl {
public:
  void begin();
  bool keyPressed() const;

  // Apply accepted manual control requests. Only a local change on the
  // transmitter may send a manual packet; received states are never echoed.
  void setLocalState(bool value);
  void setRemoteState(bool value);

  // Retain the existing blocking keying loop until the cooperative conversion.
  void runKeyMode();
};

extern ManualControl manualControl;
