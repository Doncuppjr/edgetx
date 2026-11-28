#include "../../radio/src/bluetooth_update_caps.h"
#include <assert.h>
int main() {
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_UART,UPDATE_UART460800")==12);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_UART460800_EXTRA")==0);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_UART,UPDATE_UART460800,UPDATE_NRF_BLE")==28);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_NRF_BLE_EXTRA")==0);
 assert(!strcmp(bluetoothNordicDfuAddress("OK+UPDATE:NRFBLE,AABBCD0023FF"), "AABBCD0023FF"));
 assert(bluetoothNordicDfuAddress("OK+UPDATE:NRFBLE,AABBCD0023F")==nullptr);
 assert(bluetoothNordicDfuAddress("OK+UPDATE:NRFBLE,AABBCD0023FF0")==nullptr);
 assert(bluetoothNordicDfuAddress("OK+UPDATE:NRFBLE,AABBCD0023FG")==nullptr);
 assert(bluetoothNordicDfuAddress("OK+UPDATE:BLE,123456")==nullptr);
 assert(bluetoothNordicDfuAddress(nullptr)==nullptr);
 assert(bluetoothParseUpdateCaps(nullptr)==0);
 assert(bluetoothParseUpdateCaps("Central:123456789012")==0);
 assert(bluetoothParseUpdateCaps("OK+Txpw:2")==0);
 assert(bluetoothParseUpdateCaps("OK+CAPS:2,UPDATE_UART")==0);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_UART_EXTRA")==0);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_WIFI,UPDATE_BLE")==3);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,UPDATE_WIFI,UPDATE_BLE,UPDATE_UART")==7);
 assert(bluetoothParseUpdateCaps("OK+CAPS:1,OTHER,UPDATE_UART,UPDATE_UART")==4);
}
