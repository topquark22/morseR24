#pragma once

#include <Arduino.h>

class Application {
public:
  enum class Source : uint8_t {
    SERIAL_INPUT,
    RADIO_PACKET
  };

  void begin();
  void service();
  void enterFault(const __FlashStringHelper* cause, bool blink = true);

  // Shared setting actions. Only serial-originated settings are transmitted.
  bool setSpeed(uint32_t t_dot_ms, Source source);
  bool setPause(uint32_t t_pause_ms, Source source);
  bool setFollow(uint32_t follow, Source source);

  void resumeMessage();
  void clearMessage();
  void beginMessageEdit();
  void finishMessageEdit();
  void setManualOutput(bool value);

  bool localKeyActive() const { return mode_ == Mode::LOCAL_KEY; }

private:
  enum class Mode : uint8_t {
    PLAYBACK,
    LOCAL_KEY,
    LOCAL_SERIAL,
    REMOTE_MANUAL,
    EDITING,
    PAUSED,
    FAULT
  };

  void setMode(Mode mode);
  void enterLocalKey();
  void serviceLocalKey();
  void setManualKeyState(bool value);
  void serviceTransmitter();
  void serviceReceiver();
  void dispatchRadioPacket();
  void publishMessage();

  Mode mode_ = Mode::PLAYBACK;
  bool syncAfterPause_ = false;
};

extern Application application;
