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
}
