#ifndef PRINTER_SELECT_SCREEN_H
#define PRINTER_SELECT_SCREEN_H

#include "../configuration/config.h"
#include "../configuration/device_profile.h"

extern TFT_eSPI tft;

void displayPrinterSelectScreen() {
  tft.fillScreen(COLOR_BG);

  tft.setFreeFont(&FreeSansBold9pt7b);
  tft.setTextColor(COLOR_HEADER);
  tft.setCursor(65, 20);
  tft.println(F("SELECT PRINTER"));
  tft.drawLine(0, 30, 320, 30, COLOR_LINE);

  tft.setFreeFont(&FreeSans9pt7b);
  tft.setTextColor(COLOR_TEXT);
  for (size_t i = 0; i < DEVICE_PROFILE_OPTION_COUNT; ++i) {
    const DeviceProfileOption& option = DEVICE_PROFILE_OPTIONS[i];
    tft.setCursor(20, 65 + (i * 30));
    tft.print(option.id);
    tft.print(F(" - "));
    tft.print(option.barangay);
    if (option.id == g_deviceId) {
      tft.print(F(" (Default)"));
    }
    if (g_printerMac == option.slaveMac) {
      tft.print(F(" (Selected)"));
    }
    tft.println();
  }

  tft.drawLine(0, 180, 320, 180, COLOR_LINE);
  tft.setTextColor(COLOR_LABEL);
  tft.setCursor(35, 210);
  tft.println(F("Press # to cancel"));
}

#endif // PRINTER_SELECT_SCREEN_H
