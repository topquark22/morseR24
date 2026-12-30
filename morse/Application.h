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

  // Transitional calls from blocking playback.
  bool playbackInterrupted();
  bool localKeyActive() const { return localKeyActive_; }

private:
  bool serviceLocalKey();
  void setManualKeyState(bool value);
  void serviceTransmitter();
  void serviceReceiver();
  void dispatchRadioPacket();
  void publishMessage();

  bool localKeyActive_ = false;

  // Preserve the legacy one-idle-iteration gate after an editor commit.
  bool skipPlaybackOnce_ = false;
};

extern Application application;
