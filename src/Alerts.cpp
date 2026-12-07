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
BLEService eventService(kServiceUuid);
BLECharacteristic eventNotify(kNotifyUuid, BLERead | BLENotify, 20);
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

// True if a notification now would have to wait for a free controller buffer that may
// never come. (0 buffers: not reported yet, nothing known.)
bool bleBuffersFull() {
    const uint8_t buffers = ble_hci_buffers();
    return buffers > 0 && ble_hci_in_flight() >= buffers;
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
    sequenceNumber = static_cast<uint16_t>((sequenceNumber + 1) % 1000);
    const uint32_t now = millis();
    char msg[21];
    const int n = std::snprintf(msg, sizeof(msg), "%c,%u,%lu,%u", kind,
        static_cast<unsigned>(sequenceNumber), static_cast<unsigned long>(now),
        static_cast<unsigned>(score));
    if (n < 1 || n > 20) return false;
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
    startBle();
}
bool isConnected() { return bleReady && BLE.connected(); }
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
void update() {
    uint32_t now = millis();
    if (!bleReady && static_cast<uint32_t>(now - lastBleAttemptMs) >= kBleRetryMs) {
        startBle();
        now = millis();
    }
    if (bleReady) BLE.poll(); // must run much more frequently than once per second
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
    bool on = false;
    if (ledAlertActive) {
        if (static_cast<uint32_t>(now - ledAlertStartMs) >= kLedAlertDurationMs) {
            ledAlertActive = false;
        } else {
            on = ((now - ledAlertStartMs) / kBlinkHalfPeriodMs) % 2 == 0;
        }
    }
    if (on != previousLedOn) {
        digitalWrite(LED_BUILTIN, on ? LOW : HIGH);
        previousLedOn = on;
    }
}
} // namespace Alerts
#endif // SYNAPSENSE_BLE
