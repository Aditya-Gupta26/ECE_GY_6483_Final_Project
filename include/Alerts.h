#pragma once
#include <Arduino.h>
namespace Alerts {
  enum class State : uint8_t { Monitoring=0, Candidate=1, Alert=2, Cooldown=3, Fault=4 };
  void begin();
  void update();
  void setState(State state);
  bool sendSuspectedEvent(uint8_t score); // only once per new detection
  bool sendTestEvent(uint8_t score);
  bool isConnected();
  State state();
  // Two-stage alert (two_stage.h): prompt "P,seq" (blue LED), cancel "C,seq" (green LED).
  bool sendPrompt();
  bool sendCancelled();
  void setPrompt(bool on);
  void endEpisode();
  // Live values (live_values.h): up to 6 lines of 20 bytes, best effort.
  void setLive(const char *const lines[], unsigned count);
  // Newest phone command (characteristic c6b1d0e2), returned once.
  bool takeCommand(char *out, size_t cap);
  // Reply line on the alert characteristic; dropped if nobody listens.
  bool sendText(const char *msg);
}
