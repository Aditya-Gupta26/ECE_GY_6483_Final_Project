#if defined(SYNAPSENSE_BLE)
#include "Alerts.h"
#include "console.h"
#include <ArduinoBLE.h>
#include <cstdio>
#include <cstring>

namespace {
const char kServiceUuid[] = "c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11";
const char kNotifyUuid[]  = "c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11";
BLEService eventService(kServiceUuid);
BLECharacteristic eventNotify(kNotifyUuid, BLERead | BLENotify, 20);
Alerts::State currentState = Alerts::State::Monitoring;
bool bleReady = false;
uint16_t sequenceNumber = 0;
uint32_t lastStatusMs = 0;
uint32_t ledAlertStartMs = 0;
bool ledAlertActive = false;
bool previousLedOn = false;
constexpr uint32_t kLedAlertDurationMs = 6000;
constexpr uint32_t kStatusIntervalMs = 5000;
constexpr uint32_t kBlinkHalfPeriodMs = 220;

bool notifyText(const char *msg) {
    if (!bleReady || !BLE.connected() || !eventNotify.subscribed()) return false;
    const size_t n = std::strlen(msg);
    if (n == 0 || n > 20) return false;
    return eventNotify.writeValue(reinterpret_cast<const uint8_t *>(msg), static_cast<int>(n)) > 0;
}
void sendStatus() {
    char msg[21];
    std::snprintf(msg, sizeof(msg), "S,%u", static_cast<unsigned>(currentState));
    notifyText(msg); // best effort; no fake battery value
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
    console_printf("Part C: %s -> %s", msg, queued ? "BLE queued" : "no subscriber");
    return queued;
}
}
namespace Alerts {
void begin() {
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, HIGH); // XIAO user LED active LOW
    bleReady = BLE.begin();
    if (!bleReady) {
        console_printf("Part C: ArduinoBLE initialization failed (LED still available)");
        return;
    }
    BLE.setDeviceName("SynapSense");
    BLE.setLocalName("SynapSense");
    // Use name-only advertising: 128-bit UUID plus name may exceed 31-byte legacy advertising payload.
    // The custom service remains discoverable after connecting.
    eventService.addCharacteristic(eventNotify);
    BLE.addService(eventService);
    const char initStatus[] = "S,0";
    eventNotify.writeValue(reinterpret_cast<const uint8_t *>(initStatus), sizeof(initStatus)-1);
    if (!BLE.advertise()) {
        console_printf("Part C: BLE advertising failed; check scan data / library version");
        bleReady = false;
        return;
    }
    console_printf("Part C: ArduinoBLE advertising as SynapSense");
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
    if (bleReady) BLE.poll(); // must run much more frequently than once per second
    const uint32_t now = millis();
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
