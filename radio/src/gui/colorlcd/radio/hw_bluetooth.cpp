/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "hw_bluetooth.h"

#include "choice.h"
#include "dialog.h"
#include "edgetx.h"
#include "getset_helpers.h"
#include "menu.h"
#include "static.h"
#include "textedit.h"

#if defined(UART4_POSE_AUDIO_BENCH)
#include "../model/trainer_bluetooth.h"
#include "page.h"
#include "slider.h"
#include "targets/common/arm/stm32/bluetooth_driver.h"
#endif

#define SET_DIRTY() storageDirty(EE_GENERAL)

static const lv_coord_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(3),
                                     LV_GRID_TEMPLATE_LAST};

static const lv_coord_t row_dsc[] = {LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};

class BTDetailsDialog : public BaseDialog
{
 public:
  BTDetailsDialog() : BaseDialog(STR_BLUETOOTH, true)
  {
    FlexGridLayout grid(col_dsc, row_dsc);

    if (g_eeGeneral.bluetoothMode == BLUETOOTH_TELEMETRY) {
      auto line = form->newLine(grid);
      new StaticText(line, rect_t{}, STR_BLUETOOTH_PIN_CODE);
      new StaticText(line, rect_t{}, "000000");
    }

    // Local MAC
    auto line = form->newLine(grid);
    new StaticText(line, rect_t{}, STR_BLUETOOTH_LOCAL_ADDR);
    new DynamicText(
        line, rect_t{},
        [=]() {
          return std::string(bluetooth.localAddr[0] ? bluetooth.localAddr
                                                    : "---");
        });

    // Remote MAC
    line = form->newLine(grid);
    new StaticText(line, rect_t{}, STR_BLUETOOTH_DIST_ADDR);
    new DynamicText(
        line, rect_t{},
        [=]() {
          return std::string(bluetooth.distantAddr[0] ? bluetooth.distantAddr
                                                      : "---");
        });
  }
};

// Only this specific OTA dialog uses Back as a maintenance cancel.
// Navigating Back anywhere else retains the ordinary EdgeTX behavior.
class BluetoothOtaDialog : public DynamicMessageDialog
{
 public:
  BluetoothOtaDialog()
    : DynamicMessageDialog("Bluetooth update", []() {
        if (bluetooth.updateFailed) return std::string("Update unavailable");
        if (bluetooth.updateMethod == Bluetooth::UPDATE_NONE)
          return std::string("Update canceled. Returning to Bluetooth.");
        if (bluetooth.updateMethod == Bluetooth::UPDATE_UART) {
          switch (bluetooth.usbPhase) {
            case Bluetooth::USB_WAITING: return std::string("Connect radio USB to the browser installer.");
            case Bluetooth::USB_RUNNING: return std::string("USB forwarding. Keep USB connected.");
            case Bluetooth::USB_RECOVERY: return std::string("Update not confirmed. Reconnect installer to retry, or power-cycle module.");
            case Bluetooth::USB_RESTARTING: return std::string("Checking module restart...");
            case Bluetooth::USB_RESTART_FAILED: return std::string("Restart not confirmed. Power-cycle the radio.");
            case Bluetooth::USB_RESTORED: return std::string("Module restarted. Bluetooth restored.");
            default: break;
          }
        }
        if (bluetooth.updateMethod == Bluetooth::UPDATE_NRF_BLE &&
            bluetooth.updateDfuAddress[0]) {
          std::string address;
          for (size_t i = 0; i < 12; i += 2) {
            if (i) address += ':';
            address.append(bluetooth.updateDfuAddress + i, 2);
          }
          return std::string("Use Nordic Legacy DFU with AdaDFU ") + address +
                 ". Press Back after the transfer.";
        }
        if (!bluetooth.updatePin[0]) return std::string("Preparing module...");
        return std::string(bluetooth.updateMethod == Bluetooth::UPDATE_WIFI ? "Wi-Fi password: BT" : "Bluetooth PIN: ") + bluetooth.updatePin;
      }, "Back closes this screen.")
  {
  }

 protected:
  void onCancel() override
  {
    // Close on the first Back event. The Bluetooth task owns cancellation,
    // including preserving an interrupted ROM session for installer retry.
    bluetooth.requestOtaCancel();
    BaseDialog::onCancel();
  }
  void onClicked() override { onCancel(); }
};

BluetoothConfigWindow::BluetoothConfigWindow(Window* parent, FlexGridLayout& grid)
{
  auto line = parent->newLine(grid);
  line->padLeft(PAD_SMALL);
  new StaticText(line, rect_t{}, STR_MODE);

  auto box = new Window(line, rect_t{});
  box->padAll(PAD_TINY);
  box->setFlexLayout(LV_FLEX_FLOW_ROW_WRAP, PAD_SMALL);
  lv_obj_set_style_grid_cell_x_align(box->getLvObj(), LV_GRID_ALIGN_STRETCH, 0);
  lv_obj_set_style_flex_cross_place(box->getLvObj(), LV_FLEX_ALIGN_CENTER, 0);

  auto setMode = [this](int value) {
    g_eeGeneral.bluetoothMode = value;
    settingsBtn->show(value != BLUETOOTH_OFF);
    otaBtn->show(value != BLUETOOTH_OFF);
    nameEdit->show(value != BLUETOOTH_OFF);
    SET_DIRTY();
  };
#if defined(UART4_POSE_AUDIO_BENCH)
  new Choice(box, rect_t{}, std::vector<std::string>{
      "Off", "Telemetry", "Auto (trainer / tracker)", "Trainer", "Head tracker"
#if defined(PCBTX16SMK3)
      , "Head tracker + trainer"
#endif
      },
      0,
#if defined(PCBTX16SMK3)
      5,
#else
      4,
#endif
      [] {
        if (g_eeGeneral.bluetoothMode != BLUETOOTH_TRAINER)
          return int(g_eeGeneral.bluetoothMode);
        const auto input = g_eeGeneral.bluetoothInput;
#if defined(PCBTX16SMK3)
        return 2 + int(input);
#else
        return input <= BT_INPUT_TRACKER ? 2 + int(input) : 2;
#endif
      }, [setMode](int value) {
        if (value >= 2) g_eeGeneral.bluetoothInput = value - 2;
        setMode(value >= 2 ? int(BLUETOOTH_TRAINER) : value);
      });
#else
  new Choice(box, rect_t{}, STR_BLUETOOTH_MODES, BLUETOOTH_OFF, BLUETOOTH_TRAINER,
             GET_DEFAULT(g_eeGeneral.bluetoothMode), setMode);
#endif

  settingsBtn =
      new TextButton(box, rect_t{}, LV_SYMBOL_SETTINGS, [=]() -> uint8_t {
        new BTDetailsDialog();
        return 0;
      });
  settingsBtn->show(g_eeGeneral.bluetoothMode != BLUETOOTH_OFF);

  // Optional protocol extension: the module may support AT+OTA.
  // Confirmation is required because Trainer/Telemetry will stop.
  otaBtn = new TextButton(box, rect_t{}, "Update module",
      [=]() -> uint8_t {
        auto menu = new Menu();
        menu->setTitle("Module update method");
#if defined(BLUETOOTH_USB_UPDATE)
        if (bluetooth.state == BLUETOOTH_STATE_USB_ACTIVE ||
            bluetooth.usbPhase == Bluetooth::USB_RESTARTING ||
            bluetooth.usbPhase == Bluetooth::USB_RESTART_FAILED) {
          menu->addLine("USB update status", [](){ new BluetoothOtaDialog(); });
          return 0;
        }
#endif
        auto start = [](Bluetooth::UpdateMethod method) {
          new ConfirmDialog("Bluetooth update",
            "Stop Bluetooth and update the module?",
            [=]() { bluetooth.requestOta(method); new BluetoothOtaDialog(); });
        };
        if (bluetooth.updateCapabilities & Bluetooth::UPDATE_WIFI)
          menu->addLine("Wi-Fi", [=]() { start(Bluetooth::UPDATE_WIFI); });
        if (bluetooth.updateCapabilities & Bluetooth::UPDATE_NRF_BLE)
          menu->addLine("Bluetooth (Nordic DFU)", [=]() { start(Bluetooth::UPDATE_NRF_BLE); });
        if (bluetooth.updateCapabilities & Bluetooth::UPDATE_BLE)
          menu->addLine("Bluetooth", [=]() { start(Bluetooth::UPDATE_BLE); });
#if defined(BLUETOOTH_USB_UPDATE)
        if (bluetooth.updateCapabilities & Bluetooth::UPDATE_UART)
          menu->addLine("USB", [=]() { start(Bluetooth::UPDATE_UART); });
#endif
        if (!bluetooth.updateCapabilities)
          menu->addLine("No supported update methods", [](){});
        return 0;
      });
  otaBtn->show(g_eeGeneral.bluetoothMode != BLUETOOTH_OFF);

  // BT radio name
  nameEdit = parent->newLine(grid);
  nameEdit->padLeft(PAD_SMALL);
  new StaticText(nameEdit, rect_t{}, STR_NAME);

  box = new Window(nameEdit, rect_t{});
  box->padAll(PAD_TINY);
  box->setFlexLayout(LV_FLEX_FLOW_ROW_WRAP, PAD_SMALL);
  lv_obj_set_style_grid_cell_x_align(box->getLvObj(), LV_GRID_ALIGN_STRETCH, 0);
  lv_obj_set_style_flex_cross_place(box->getLvObj(), LV_FLEX_ALIGN_CENTER, 0);
  new RadioTextEdit(box, rect_t{}, g_eeGeneral.bluetoothName,
                    LEN_BLUETOOTH_NAME);
  nameEdit->show(g_eeGeneral.bluetoothMode != BLUETOOTH_OFF);
}

#if defined(UART4_POSE_AUDIO_BENCH)
class BluetoothTool : public Page
{
 public:
  BluetoothTool() :
      Page(ICON_RADIO_TOOLS),
      module(preparePage(), grid)
  {
    auto baudRow = body->newLine(grid);
    new StaticText(baudRow, rect_t{}, "UART baud");
    new Choice(baudRow, rect_t{}, std::vector<std::string>{
        "Auto (fastest common)", "115200"},
        BT_BAUD_AUTO, BT_BAUD_115200, [] {
          return g_eeGeneral.bluetoothBaudrate == BT_BAUD_115200 ?
              BT_BAUD_115200 : BT_BAUD_AUTO;
        }, [](int baud) {
          g_eeGeneral.bluetoothBaudrate = baud;
          SET_DIRTY();
        });
    new DynamicText(body, rect_t{}, []() -> std::string {
      if (serialBluetoothRoutingPending()) return "Restart the radio to apply AUX routing";
      const auto port = serialBluetoothPort();
      if (port < 0) return "Assign Bluetooth module to an AUX port in Hardware";
      const std::string prefix = std::string(serialGetPort(port)->name) + "  |  ";
#if !defined(SIMU)
      const auto baud = bluetoothBenchBaud();
      if (bluetooth.state >= BLUETOOTH_STATE_IDLE && baud)
        return prefix + std::to_string(baud) + " baud";
#endif
      return prefix + (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF ?
          "Bluetooth off" : "Waiting for module");
    });

    new Subtitle(body, "Trainer / head tracker");
    new DynamicText(body, rect_t{}, []() -> std::string {
      if (g_eeGeneral.bluetoothMode != BLUETOOTH_TRAINER)
        return "Select a trainer or tracker mode above";
      if (!IS_BLUETOOTH_TRAINER())
        return "Select a Bluetooth trainer mode in Model Setup";
      return g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH ?
          "Current model: Bluetooth master" : "Current model: Bluetooth slave";
    });
    tracker = new BluetoothTrainerWindow(body);
    tracker->setMaster(g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH);
    tracker->refresh();

    headphonesHeading = new Subtitle(body, "Headphones");
    audioStatus = new StaticText(body, rect_t{}, "");
    feedback = new StaticText(body, rect_t{}, "");
    auto buttons = new Window(body, rect_t{});
    buttons->setFlexLayout(LV_FLEX_FLOW_ROW_WRAP, PAD_SMALL);
#if !defined(SIMU)
    scan = new TextButton(buttons, rect_t{}, "Scan", [this]() {
      report(bluetoothHeadphonesCommand(1));
      return 0;
    });
    connect = new TextButton(buttons, rect_t{}, "Connect", [this]() {
      const auto state = bluetoothHeadphonesStatus();
      report(bluetoothHeadphonesCommand(state.flags & 13 ? 3 : 2));
      return 0;
    });
    test = new TextButton(buttons, rect_t{}, "Play test cue", [this]() {
      report(bluetoothHeadphonesTestCue());
      return 0;
    });
    auto volume = body->newLine(grid);
    new DynamicText(volume, rect_t{}, [] {
      return "Volume " + std::to_string(bluetoothHeadphonesStatus().volume) + "%";
    });
    volumeSlider = new Slider(volume, lv_pct(65), 0, 100,
        [] { return bluetoothHeadphonesStatus().volume; },
        [this](int value) { report(bluetoothHeadphonesVolume(value)); });
#endif
    refresh();
  }

  void checkEvents() override
  {
    Page::checkEvents();
    refresh();
  }

 private:
  FlexGridLayout grid{col_dsc, row_dsc, PAD_TINY};
  BluetoothConfigWindow module;
  BluetoothTrainerWindow* tracker = nullptr;
  StaticText* headphonesHeading = nullptr;
  StaticText* audioStatus = nullptr;
  StaticText* feedback = nullptr;
#if !defined(SIMU)
  TextButton* scan = nullptr;
  TextButton* connect = nullptr;
  TextButton* test = nullptr;
  Slider* volumeSlider = nullptr;

  void report(bool accepted)
  {
    feedback->setText(accepted ? "" : "Request unavailable. Try again.");
  }
#endif

  Window* preparePage()
  {
    header->setTitle(STR_MENUTOOLS);
    header->setTitle2(STR_BLUETOOTH);
    body->setFlexLayout(LV_FLEX_FLOW_COLUMN, PAD_SMALL);
    body->padBottom(PAD_LARGE);
    new TextButton(body, rect_t{}, "Headphones", [this]() {
      lv_obj_scroll_to_view(headphonesHeading->getLvObj(), LV_ANIM_OFF);
      return 0;
    });
    new Subtitle(body, "Module");
    return body;
  }

  void refresh()
  {
    tracker->show(serialBluetoothPort() >= 0 &&
                  g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
                  IS_BLUETOOTH_TRAINER());
#if !defined(SIMU)
    const auto state = bluetoothHeadphonesStatus();
    const bool available = state.flags & 0x80;
    const bool connecting = (state.flags & 12) == 4;
    const bool connected = state.flags & 8;
    const bool found = state.flags & 2;
    const bool scanning = state.flags & 1;
    scan->enable(available && !scanning && !connecting);
    connect->setText(connecting || scanning ? "Cancel" :
                     connected ? "Disconnect" : "Connect");
    connect->enable(available && (connecting || scanning || connected || found));
    test->enable(available && state.ready);
    volumeSlider->enable(available);
    const char* unavailable = "Connect a tracker or trainer to check Anchor audio";
    if (serialBluetoothPort() < 0) unavailable = "Assign an AUX port to Bluetooth";
    else if (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF) unavailable = "Bluetooth is off";
    else if (bluetooth.state == BLUETOOTH_STATE_CONNECTED) {
      unavailable = bluetoothBenchBaud() >= 1000000 ?
          "Connected module has not reported audio support" : "Anchor audio requires 1 Mbaud";
    }
    const char* message = !available ? unavailable :
        state.ready ? "Remote audio ready" : connected ? "Waiting for receiver" :
        connecting ? "Connecting..." : scanning ? "Scanning..." :
        found ? "Receiver found" : "No receiver connected";
    char line[112];
    if (found) {
      const auto& a = state.address;
      snprintf(line, sizeof(line),
               "%s  %02X:%02X:%02X:%02X:%02X:%02X  |  Internal speaker %s",
               message, a[5], a[4], a[3], a[2], a[1], a[0],
               state.speakerOff ? "off" : "on");
    } else {
      snprintf(line, sizeof(line), "%s  |  Internal speaker %s", message,
               state.speakerOff ? "off" : "on");
    }
    audioStatus->setText(line);
#else
    audioStatus->setText("Anchor audio requires a radio");
#endif
  }
};

void openBluetoothTool()
{
  new BluetoothTool();
}
#endif
