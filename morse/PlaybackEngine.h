#pragma once

class PlaybackEngine {
public:
  bool enabled() const { return enabled_; }
  void setEnabled(bool enabled) { enabled_ = enabled; }

  // Play one message from the beginning using the existing blocking timing
  // and character-boundary interruption checks, including the repetition pause.
  void playMessage();

  // Preserve the quiet interval before the legacy resume command synchronizes
  // the message. This neither enables playback nor transmits anything.
  void prepareResume();

private:
  bool enabled_ = true;
};

extern PlaybackEngine playbackEngine;
