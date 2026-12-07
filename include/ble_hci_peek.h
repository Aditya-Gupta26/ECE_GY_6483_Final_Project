// ble_hci_peek.h - access to ArduinoBLE 1.4.1's HCI flow-control count, for two
// workarounds in Alerts.cpp (docs/INTEGRATION.md, open issue 16).
//
// ArduinoBLE counts the data packets it has handed to the Bluetooth controller and that
// the controller has not yet reported as sent ("in flight"). With all of the controller's
// buffers in flight, the next send waits in a loop, without sleeping, until one is
// reported free (HCIClass::sendAclPkt). Two problems, both measured on the XIAO
// (2026-12-06):
//  - The count is not cleared when the phone disconnects, although the controller drops
//    that connection's packets and never reports them: each disconnect with a packet in
//    flight loses a buffer for good (seen: 1 of 4 stuck for an hour).
//  - With every buffer in flight on a link that has stopped, the send never returns:
//    loop() hangs and the watchdog resets the board.
#pragma once
#include <stdint.h>

uint8_t ble_hci_in_flight(void);       // packets handed over and not yet reported sent
uint8_t ble_hci_buffers(void);         // the controller's buffers (0 before BLE.begin())
void ble_hci_forget_in_flight(void);   // after a disconnection: the controller dropped them
void ble_hci_set_in_flight(uint8_t n); // tests only (env xiao_stall): simulate stuck buffers
