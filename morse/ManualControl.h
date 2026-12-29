#pragma once

class ManualControl {
public:
  void begin();
  bool keyPressed() const;

  // Apply the accepted manual state. Application decides whether to transmit it.
  void setState(bool value);

  // Retain the existing blocking keying loop until the cooperative conversion.
  void runKeyMode();
};

extern ManualControl manualControl;
