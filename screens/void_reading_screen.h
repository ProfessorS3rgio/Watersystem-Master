#ifndef VOID_READING_SCREEN_H
#define VOID_READING_SCREEN_H

#include "../configuration/config.h"
#include "../database/customers_database.h"
#include "../database/bill_database.h"

extern TFT_eSPI tft;
extern Customer* currentCustomer;

static String fitVoidReadingText(const String& text, int maxWidth) {
  if (maxWidth <= 0) return String("");
  if (tft.textWidth(text) <= maxWidth) return text;

  const String ellipsis("...");
  String fitted = text;
  while (fitted.length() > 0 && tft.textWidth(fitted + ellipsis) > maxWidth) {
    fitted.remove(fitted.length() - 1);
  }
  return tft.textWidth(ellipsis) <= maxWidth ? fitted + ellipsis : String("");
}

static void printVoidReadingField(const String& label, const String& value,
                                  int x, int y, int maxWidth,
                                  uint16_t valueColor) {
  tft.setCursor(x, y);
  tft.setTextColor(COLOR_LABEL);
  tft.print(label);

  const int valueWidth = maxWidth - tft.textWidth(label);
  if (valueWidth <= 0) return;

  tft.setTextColor(valueColor);
  tft.print(fitVoidReadingText(value, valueWidth));
}

void displayVoidReadingScreen() {
  tft.fillScreen(COLOR_BG);

  if (currentCustomer == nullptr) return;

  unsigned long previousReading = 0;
  unsigned long currentReadingValue = 0;
  unsigned long usage = 0;
  String createdAt;
  String billStatus;
  if (!getLatestReadingForCustomer(currentCustomer->customer_id,
                                   previousReading,
                                   currentReadingValue,
                                   usage,
                                   createdAt,
                                   billStatus)) {
    tft.setTextColor(TFT_RED);
    tft.setCursor(25, 70);
    tft.println(F("No reading found"));
    tft.setTextColor(COLOR_LABEL);
    tft.setCursor(35, 120);
    tft.println(F("Press C to cancel"));
    return;
  }

  tft.fillRect(0, 0, 320, 5, TFT_BLUE);
  tft.fillRect(0, 235, 320, 5, TFT_BLUE);
  tft.setFreeFont(&FreeSansBold9pt7b);
  tft.setTextColor(COLOR_HEADER);
  tft.setCursor(75, 25);
  tft.println(F("VOID READING"));
  tft.drawLine(0, 35, 320, 35, COLOR_LINE);

  const int leftX = 10;
  const int rightX = 170;
  const int columnWidth = 140;

  tft.setFreeFont(&FreeSans9pt7b);
  printVoidReadingField(String(F("Account: ")),
                        String(currentCustomer->account_no),
                        leftX, 60, columnWidth, COLOR_TEXT);
  printVoidReadingField(String(F("Bill: ")),
                        billStatus.length() > 0 ? billStatus : String(F("None")),
                        rightX, 60, columnWidth,
                        billStatus == "Paid" ? TFT_RED : COLOR_TEXT);

  printVoidReadingField(String(F("Name: ")),
                        String(currentCustomer->customer_name),
                        leftX, 86, 300, COLOR_TEXT);

  printVoidReadingField(String(F("Previous: ")), String(previousReading),
                        leftX, 116, columnWidth, COLOR_AMOUNT);
  printVoidReadingField(String(F("Latest: ")), String(currentReadingValue),
                        rightX, 116, columnWidth, COLOR_AMOUNT);

  printVoidReadingField(String(F("Usage: ")), String(usage) + String(F(" m3")),
                        leftX, 146, columnWidth, COLOR_AMOUNT);
  const String recordedDate = createdAt.length() >= 10
                                 ? createdAt.substring(0, 10)
                                 : String(F("Unknown"));
  printVoidReadingField(String(F("Date: ")), recordedDate,
                        rightX, 146, columnWidth, COLOR_TEXT);

  tft.setTextColor(COLOR_LABEL);
  tft.setCursor(45, 220);
  tft.println(F("D-Void Reading  C-Cancel"));
}

#endif // VOID_READING_SCREEN_H
