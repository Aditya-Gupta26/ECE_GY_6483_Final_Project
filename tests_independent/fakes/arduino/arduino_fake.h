// arduino_fake.h - control and inspection API for the Arduino / ArduinoBLE / console
// fakes in this directory (used by tests_independent/alerts and tests_independent/glue).
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

class BLECharacteristic;
class BLEService;

namespace fake {

// Arduino clock and pins.
extern uint32_t millis_now;
struct PinWrite { int pin; int value; uint32_t t_ms; };
struct PinModeCall { int pin; int mode; };
std::vector<PinWrite> &pin_writes();
std::vector<PinModeCall> &pin_modes();

// ArduinoBLE.
struct BleWrite {
    std::string value;     // bytes passed to writeValue (as text)
    int length;            // length argument
    bool delivered;        // a notification really went out: peer connected and subscribed
    uint32_t t_ms;
    size_t console_lines;  // console_printf lines written before this write (ordering checks)
};
struct Ble {
    // scripted behaviour
    int begin_result = 1;          // BLE.begin()
    int advertise_result = 1;      // BLE.advertise()
    bool connected = false;        // BLE.connected()
    bool subscribed = false;       // characteristic.subscribed()
    bool notify_fails = false;     // a delivered notification returns 0 (e.g. no buffer)
    // ArduinoBLE's HCI flow control (include/ble_hci_peek.h): packets in flight and the
    // controller's buffers. A real writeValue() with every buffer in flight never returns
    // on a dead link; here it is recorded (writes_while_full) so tests can forbid it.
    int hci_in_flight = 0;
    int hci_buffers = 4;
    long writes_while_full = 0;
    bool disconnect_drops_link = true;   // BLE.disconnect() makes connected() false
    // recorded
    long begin_calls = 0, advertise_calls = 0, poll_calls = 0, disconnect_calls = 0;
    std::string device_name, local_name;
    std::vector<std::string> calls;                   // order of BLE calls
    std::vector<BLEService *> services_added;
    std::vector<BLECharacteristic *> characteristics; // every constructed characteristic
    std::vector<std::string> service_uuids;           // every constructed service
    std::vector<std::pair<std::string, std::string>> attached;   // (service uuid, characteristic uuid)
    std::vector<BleWrite> writes;
    std::string value;             // current characteristic value (what a GATT read returns)
    // The live-values characteristic (docs/ROADMAP.md appendix A), recorded apart from the
    // alert characteristic above: its own subscription, value and writes.
    std::string live_uuid = "c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11";
    bool live_subscribed = false;
    std::vector<BleWrite> live_writes;
    std::string live_value;
    // The command characteristic (phone -> watch, docs/ROADMAP.md appendix A): a test sets
    // command_value and command_written as if the phone had written it.
    std::string command_uuid = "c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11";
    std::string command_value;
    bool command_written = false;
    long command_reads = 0;
};
Ble &ble();

// console.h
std::vector<std::string> &console_printf_lines();   // console_printf output (text as formatted)
std::vector<std::string> &console_writes();         // console_write buffers
extern bool console_listening;                      // return value of console_* calls

// Serial (C smoke build only)
extern std::string serial_input;

}  // namespace fake
