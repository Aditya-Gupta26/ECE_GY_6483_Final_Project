// ble_hci_peek.h - ArduinoBLE 1.4.1's count of HCI packets in flight, for Alerts.cpp.
// Library traps: the count survives a disconnect, leaking controller buffers, and with every
// buffer in flight on a stalled link the next send spins forever (HCIClass::sendAclPkt).
#pragma once
#include <stdint.h>

uint8_t ble_hci_in_flight(void);       // packets handed over and not yet reported sent
uint8_t ble_hci_buffers(void);         // the controller's buffers (0 before BLE.begin())
void ble_hci_forget_in_flight(void);   // after a disconnection: the controller dropped them
void ble_hci_set_in_flight(uint8_t n); // tests only (env xiao_stall): simulate stuck buffers
