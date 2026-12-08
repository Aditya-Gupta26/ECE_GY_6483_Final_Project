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
  State state();   // the state last reported to the phone
  // The two-stage alert (include/two_stage.h). sendPrompt: "P,seq" (a silent log line for
  // the phone) and the blue LED; the episode's E or C uses the same seq. sendCancelled:
  // "C,seq" and a 1 s green LED. setPrompt: the blue LED on or off. endEpisode: the next
  // prompt or alert takes a new number.
  bool sendPrompt();
  bool sendCancelled();
  void setPrompt(bool on);
  void endEpisode();
  // The dashboard's live values (live_values.h): up to 6 lines of at most 20 bytes, sent
  // on their own characteristic, one per update(), best effort.
  void setLive(const char *const lines[], unsigned count);
  // Phone -> watch commands (characteristic c6b1d0e2): the newest one written, once.
  bool takeCommand(char *out, size_t cap);
  // A reply line on the alert characteristic (e.g. "K,ok,..."); not kept if nobody listens.
  bool sendText(const char *msg);
}
