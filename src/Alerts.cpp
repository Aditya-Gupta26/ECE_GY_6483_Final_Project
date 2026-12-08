#if defined(SYNAPSENSE_BLE)
#include "Alerts.h"
#include "console.h"
#include "ble_hci_peek.h"
#include <ArduinoBLE.h>
#include <cstdio>
#include <cstring>

namespace {
const char kServiceUuid[] = "c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11";
const char kNotifyUuid[]  = "c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11";
// The dashboard's live values (lib/imu_core/src/live_values.h): their own characteristic,
// so a line every second never overwrites an alert (nRF Connect shows only the latest
// value) and is never kept or retried. UUID next to the planned write characteristic (e2).
const char kLiveUuid[]    = "c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11";
// Phone -> watch commands (docs/ROADMAP.md appendix A), plain text of at most 20 bytes, e.g.
// "K,start" for the calibration. One command is held until loop() takes it.
const char kCommandUuid[] = "c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11";
BLEService eventService(kServiceUuid);
BLECharacteristic eventNotify(kNotifyUuid, BLERead | BLENotify, 20);
BLECharacteristic liveNotify(kLiveUuid, BLERead | BLENotify, 20);
BLECharacteristic commandWrite(kCommandUuid, BLEWrite | BLEWriteWithoutResponse, 20);
char commandText[21];
bool commandPending = false;
Alerts::State currentState = Alerts::State::Monitoring;
bool bleUp = false;     // BLE.begin() succeeded and the service is added (done once)
bool bleReady = false;  // advertising (or connected)
uint32_t lastBleAttemptMs = 0;
uint16_t sequenceNumber = 0;
uint32_t lastStatusMs = 0;
uint32_t ledAlertStartMs = 0;
bool ledAlertActive = false;
bool previousLedOn = false;
constexpr uint32_t kLedAlertDurationMs = 6000;
// The two-stage alert (include/two_stage.h): the XIAO's RGB LED, every colour active LOW.
// Red (LED_BUILTIN = LEDR, P0.26): the alert. Blue (LEDB, P0.06), fast blink: the stage-1
// prompt, which must not look like the red alert. Green (LEDG, P0.30), 1 s: a response was
// accepted. Red wins over green, green over blue.
bool promptOn = false;
uint32_t promptStartMs = 0;
bool ackActive = false;
uint32_t ackStartMs = 0;
bool previousGreenOn = false;
bool previousBlueOn = false;
constexpr uint32_t kAckMs = 1000;
constexpr uint32_t kPromptHalfPeriodMs = 100;
// The episode's sequence number: the prompt takes one, and its C or E uses the same, so
// the phone can tell which prompt an alert or a cancel belongs to.
bool episodeOpen = false;
uint16_t episodeSeq = 0;
// The newest live lines, sent one per update() pass; a new set replaces what is unsent.
constexpr unsigned kLiveMax = 5;
char liveLines[kLiveMax][21];
unsigned liveCount = 0;
unsigned liveNext = 0;
constexpr uint32_t kStatusIntervalMs = 5000;
constexpr uint32_t kBlinkHalfPeriodMs = 220;
constexpr uint32_t kBleRetryMs = 5000;   // retry a failed BLE start / advertising
// ArduinoBLE 1.4.1 flow control (ble_hci_peek.h): a send with every controller buffer in
// flight waits in a loop until one is reported free, which never happens on a link that
// has stopped (measured: loop() hung, watchdog reset). With every buffer in flight we
// don't send; if they stay that way this long, the link is treated as dead and dropped.
constexpr uint32_t kBleStuckMs = 3000;
bool bleBusy = false;          // every buffer in flight at the last check
uint32_t bleBusySinceMs = 0;

// Events that could not be notified (no phone subscribed at the time) are kept and sent,
// oldest first, once a phone subscribes. They keep their sequence number and uptime, so
// the phone shows when they really happened (and its duplicate filter still works).
constexpr unsigned kPendingMax = 8;      // oldest dropped when full
char pending[kPendingMax][21];
unsigned pendingHead = 0;
unsigned pendingCount = 0;

bool hasSubscriber() { return bleReady && BLE.connected() && eventNotify.subscribed(); }
bool hasLiveSubscriber() { return bleReady && BLE.connected() && liveNotify.subscribed(); }

// True if a notification now would have to wait for a free controller buffer that may
// never come. (0 buffers: not reported yet, nothing known.)
bool bleBuffersFull() {
    const uint8_t buffers = ble_hci_buffers();
    return buffers > 0 && ble_hci_in_flight() >= buffers;
}
// At least `spare` controller buffers free (and their number known): room for a live line
// that still leaves a buffer for an alert.
bool bleHasRoom(uint8_t spare) {
    const uint8_t buffers = ble_hci_buffers();
    const uint8_t inFlight = ble_hci_in_flight();
    return buffers > 0 && inFlight < buffers && buffers - inFlight >= spare;
}
uint16_t nextSequence() {
    sequenceNumber = static_cast<uint16_t>((sequenceNumber + 1) % 1000);
    return sequenceNumber;
}

// Stores msg as the characteristic's value, so a phone that READS it sees the latest
// message, and notifies it when a phone is subscribed (writeValue() does both).
// True only if a notification went out.
bool notifyText(const char *msg) {
    if (!bleReady) return false;
    const size_t n = std::strlen(msg);
    if (n == 0 || n > 20) return false;
    const bool subscriber = hasSubscriber();
    // writeValue() would wait inside ArduinoBLE for a free buffer: hold the message
    // instead (an event is kept and resent; a status is repeated within 5 s anyway).
    if (subscriber && bleBuffersFull()) return false;
    const int rc = eventNotify.writeValue(reinterpret_cast<const uint8_t *>(msg), static_cast<int>(n));
    return subscriber && rc > 0;
}
void sendStatus() {
    char msg[21];
    std::snprintf(msg, sizeof(msg), "S,%u", static_cast<unsigned>(currentState));
    notifyText(msg); // best effort; no fake battery value
}
void keepPending(const char *msg) {
    if (pendingCount == kPendingMax) {          // full: drop the oldest
        pendingHead = (pendingHead + 1) % kPendingMax;
        pendingCount--;
    }
    char *slot = pending[(pendingHead + pendingCount) % kPendingMax];
    std::strncpy(slot, msg, 20);
    slot[20] = '\0';
    pendingCount++;
}
bool sendEvent(char kind, uint8_t score) {
    if (score > 100) score = 100;
    // An alert after a prompt carries the prompt's number; anything else takes a new one.
    uint16_t seq;
    if (kind == 'E' && episodeOpen) {
        seq = episodeSeq;
        episodeOpen = false;
    } else {
        seq = nextSequence();
    }
    const uint32_t now = millis();
    char msg[21];
    const int n = std::snprintf(msg, sizeof(msg), "%c,%u,%lu,%u", kind,
        static_cast<unsigned>(seq), static_cast<unsigned long>(now),
        static_cast<unsigned>(score));
    if (n < 1 || n > 20) return false;
    promptOn = false;
    ledAlertStartMs = now;
    ledAlertActive = true; // local LED also works when BLE disconnected
    const bool queued = notifyText(msg);
    if (!queued && kind == 'E') keepPending(msg);
    const char *why = hasSubscriber() ? "BLE busy" : "no subscriber";
    console_printf("Part C: %s -> %s%s", msg, queued ? "BLE queued" : why,
                   (!queued && kind == 'E') ? ", kept for later" : "");
    return queued;
}
// Starts BLE (once) and advertising; called again every kBleRetryMs while it fails.
void startBle() {
    lastBleAttemptMs = millis();
    if (!bleUp) {
        if (!BLE.begin()) {   // on failure the library cleans up (end()), so retrying is safe
            console_printf("Part C: ArduinoBLE initialization failed (LED still available); retrying every 5 s");
            return;
        }
        BLE.setDeviceName("SynapSense");
        BLE.setLocalName("SynapSense");
        // Use name-only advertising: 128-bit UUID plus name may exceed 31-byte legacy advertising payload.
        // The custom service remains discoverable after connecting.
        eventService.addCharacteristic(eventNotify);
        eventService.addCharacteristic(liveNotify);
        eventService.addCharacteristic(commandWrite);
        BLE.addService(eventService);
        char initStatus[21];
        std::snprintf(initStatus, sizeof(initStatus), "S,%u", static_cast<unsigned>(currentState));
        eventNotify.writeValue(reinterpret_cast<const uint8_t *>(initStatus), static_cast<int>(std::strlen(initStatus)));
        bleUp = true;
    }
    if (!BLE.advertise()) {
        console_printf("Part C: BLE advertising failed; retrying every 5 s");
        return;
    }
    bleReady = true;
    console_printf("Part C: ArduinoBLE advertising as SynapSense");
}
}
namespace Alerts {
void begin() {
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, HIGH); // XIAO user LED active LOW
    pinMode(LEDG, OUTPUT);
    digitalWrite(LEDG, HIGH);
    pinMode(LEDB, OUTPUT);
    digitalWrite(LEDB, HIGH);
    startBle();
}
bool isConnected() { return bleReady && BLE.connected(); }
State state() { return currentState; }
void setState(State state) {
    if (state == currentState) return;
    currentState = state;
    sendStatus();
}
bool sendSuspectedEvent(uint8_t score) {
    currentState = State::Alert;
    sendStatus();
    return sendEvent('E',score);
}
bool sendTestEvent(uint8_t score) { return sendEvent('T',score); }
bool sendPrompt() {
    episodeSeq = nextSequence();
    episodeOpen = true;
    promptOn = true;
    promptStartMs = millis();
    char msg[21];
    std::snprintf(msg, sizeof(msg), "P,%u", static_cast<unsigned>(episodeSeq));
    const bool sent = notifyText(msg);   // a log line for the phone: not kept if nobody listens
    console_printf("Part C: %s -> %s (stage-1 prompt on the watch)", msg, sent ? "BLE queued" : "not sent");
    return sent;
}
bool sendCancelled() {
    promptOn = false;
    ackActive = true;
    ackStartMs = millis();
    char msg[21];
    std::snprintf(msg, sizeof(msg), "C,%u", static_cast<unsigned>(episodeSeq));
    const bool sent = notifyText(msg);
    console_printf("Part C: %s -> %s (the wearer responded on the watch: no alert)", msg,
                   sent ? "BLE queued" : "not sent");
    return sent;
}
void setPrompt(bool on) {
    if (on && !promptOn) promptStartMs = millis();
    promptOn = on;
}
void endEpisode() {
    episodeOpen = false;
    promptOn = false;
}
bool takeCommand(char *out, size_t cap) {
    if (!commandPending || cap == 0) return false;
    std::strncpy(out, commandText, cap - 1);
    out[cap - 1] = '\0';
    commandPending = false;
    return true;
}
bool sendText(const char *msg) {
    const bool sent = notifyText(msg);   // a reply for the phone: not kept if nobody listens
    console_printf("Part C: %s -> %s", msg, sent ? "BLE queued" : "not sent");
    return sent;
}
void setLive(const char *const lines[], unsigned count) {
    if (count > kLiveMax) count = kLiveMax;
    for (unsigned i = 0; i < count; i++) {
        std::strncpy(liveLines[i], lines[i], 20);
        liveLines[i][20] = '\0';
    }
    liveCount = count;
    liveNext = 0;
}
void update() {
    uint32_t now = millis();
    if (!bleReady && static_cast<uint32_t>(now - lastBleAttemptMs) >= kBleRetryMs) {
        startBle();
        now = millis();
    }
    if (bleReady) BLE.poll(); // must run much more frequently than once per second
    // A command written by the phone: kept (the newest wins) until loop() takes it.
    if (bleReady && commandWrite.written()) {
        int n = commandWrite.valueLength();
        if (n > 20) n = 20;
        if (n < 0) n = 0;
        std::memcpy(commandText, commandWrite.value(), static_cast<size_t>(n));
        commandText[n] = '\0';
        commandPending = n > 0;
    }
    if (bleReady) {
        if (!BLE.connected()) {
            // The controller has dropped the old link's packets and won't report them:
            // without this, each disconnect with a packet in flight loses a buffer for good.
            const uint8_t stuck = ble_hci_in_flight();
            if (stuck > 0) {
                ble_hci_forget_in_flight();
                console_printf("Part C: %u BLE packet(s) still counted in flight after the disconnect; cleared",
                               static_cast<unsigned>(stuck));
            }
            bleBusy = false;
        } else if (bleBuffersFull()) {
            if (!bleBusy) {
                bleBusy = true;
                bleBusySinceMs = now;
            } else if (static_cast<uint32_t>(now - bleBusySinceMs) >= kBleStuckMs) {
                console_printf("Part C: no BLE buffer freed for %lu ms; dropping the link (the phone can reconnect)",
                               static_cast<unsigned long>(kBleStuckMs));
                BLE.disconnect();
                bleBusy = false;
            }
        } else {
            bleBusy = false;
        }
    }
    // A phone has subscribed and events are waiting: one per pass, oldest first. The
    // current state follows with the next regular status message, kStatusIntervalMs
    // after the last event, not at once: nRF Connect shows only the latest value, and
    // an immediate status replaced the event before anyone could see it (iPhone,
    // 2026-12-06). A real state change is still sent at once (setState).
    if (pendingCount > 0 && hasSubscriber() && notifyText(pending[pendingHead])) {
        console_printf("Part C: %s -> BLE queued (kept until a phone could receive it)", pending[pendingHead]);
        pendingHead = (pendingHead + 1) % kPendingMax;
        if (--pendingCount == 0) lastStatusMs = now;
    }
    if (static_cast<uint32_t>(now - lastStatusMs) >= kStatusIntervalMs) {
        lastStatusMs = now;
        sendStatus();
    }
    // One live line per pass, only with a buffer to spare: never in an alert's way. A line
    // waits while the buffers are busy (until the next set replaces it); with nobody
    // subscribed it is dropped.
    if (liveNext < liveCount) {
        if (!hasLiveSubscriber()) {
            liveNext = liveCount;
        } else if (bleHasRoom(2)) {
            const char *line = liveLines[liveNext];
            liveNotify.writeValue(reinterpret_cast<const uint8_t *>(line), static_cast<int>(std::strlen(line)));
            liveNext++;
        }
    }
    bool on = false;
    if (ledAlertActive) {
        if (static_cast<uint32_t>(now - ledAlertStartMs) >= kLedAlertDurationMs) {
            ledAlertActive = false;
        } else {
            on = ((now - ledAlertStartMs) / kBlinkHalfPeriodMs) % 2 == 0;
        }
    }
    bool green = false;
    if (ackActive) {
        if (static_cast<uint32_t>(now - ackStartMs) >= kAckMs) ackActive = false;
        else green = !ledAlertActive;
    }
    const bool blue = promptOn && !ledAlertActive && !green &&
                      ((now - promptStartMs) / kPromptHalfPeriodMs) % 2 == 0;
    if (on != previousLedOn) {
        digitalWrite(LED_BUILTIN, on ? LOW : HIGH);
        previousLedOn = on;
    }
    if (green != previousGreenOn) {
        digitalWrite(LEDG, green ? LOW : HIGH);
        previousGreenOn = green;
    }
    if (blue != previousBlueOn) {
        digitalWrite(LEDB, blue ? LOW : HIGH);
        previousBlueOn = blue;
    }
}
} // namespace Alerts
#endif // SYNAPSENSE_BLE
