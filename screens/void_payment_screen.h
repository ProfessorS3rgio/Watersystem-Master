#ifndef VOID_PAYMENT_SCREEN_H
#define VOID_PAYMENT_SCREEN_H

#include "../configuration/config.h"
#include "../database/customers_database.h"
#include "../database/bill_database.h"
#include "../database/bill_transactions_database.h"
#include "billing_period_format.h"
#include <SD.h>
#include <RTClib.h>

// ===== EXTERNAL OBJECTS =====
extern TFT_eSPI tft;
extern Customer* currentCustomer;
extern BillTransaction currentTransaction;
extern RTC_DS3231 rtc;

// ===== FUNCTIONS FROM OTHER MODULES =====
bool getBillForCustomer(String accountNo);
bool isSDCardReady();
void deselectTftSelectSd();

static String fitVoidPaymentText(const String& text, int maxWidth) {
  if (maxWidth <= 0) return String("");
  if (tft.textWidth(text) <= maxWidth) return text;

  const String ellipsis("...");
  String fitted = text;
  while (fitted.length() > 0 && tft.textWidth(fitted + ellipsis) > maxWidth) {
    fitted.remove(fitted.length() - 1);
  }
  return tft.textWidth(ellipsis) <= maxWidth ? fitted + ellipsis : String("");
}

static void printVoidPaymentField(
    const String& label, const String& value, int x, int y, int maxWidth,
    uint16_t labelColor, uint16_t valueColor) {
  tft.setCursor(x, y);
  tft.setTextColor(labelColor);
  tft.print(label);

  const int valueWidth = maxWidth - tft.textWidth(label);
  if (valueWidth <= 0) return;

  tft.setTextColor(valueColor);
  tft.print(fitVoidPaymentText(value, valueWidth));
}

void displayVoidPaymentScreen() {
  tft.fillScreen(COLOR_BG);
  currentTransaction.bill_transaction_id = 0;
  
  Customer* cust = currentCustomer;
  if (cust == nullptr) return;
  
  // Get existing bill for customer
  bool billRetrieved = getBillForCustomer(cust->account_no);
  if (!billRetrieved) {
    // Handle error - no bill found
    tft.setTextColor(ST77XX_RED);
    tft.setTextSize(1);
    tft.setCursor(20, 50);
    tft.println(F("No outstanding bill found!"));
    tft.setCursor(20, 70);
    tft.println(F("Cannot void payment."));
    return;
  }

  const bool billHasPayment = currentBill.amountPaid > 0.0f ||
      currentBill.status.equalsIgnoreCase("Paid") ||
      currentBill.status.equalsIgnoreCase("Partially Paid");
  if (!billHasPayment) {
    tft.setTextColor(TFT_RED);
    tft.setCursor(20, 50);
    tft.println(F("No active payment found"));
    tft.setTextColor(COLOR_LABEL);
    tft.setCursor(20, 70);
    tft.println(F("Cannot void payment."));
    return;
  }
  
  // Get latest transaction for the bill
  bool transRetrieved = getLatestTransactionForBill(currentBill.refNumber, currentTransaction);
  if (!transRetrieved) {
    // No transaction found
    tft.setTextColor(ST77XX_RED);
    tft.setTextSize(1);
    tft.setCursor(20, 50);
    tft.println(F("No payment found for this bill!"));
    tft.setCursor(20, 70);
    tft.println(F("Cannot void payment."));
    return;
  }
  
  DateTime now = rtc.now();
  
  // Welcome-screen style fonts + simple borders
  tft.fillRect(0, 0, 320, 5, TFT_BLUE);
  tft.fillRect(0, 235, 320, 5, TFT_BLUE);

  tft.setFreeFont(&FreeSansBold9pt7b);
  tft.setTextColor(COLOR_HEADER);
  tft.setCursor(75, 25);
  tft.println(F("VOID PAYMENT"));
  tft.drawLine(0, 35, 320, 35, COLOR_LINE);

  // Compact layout (2.8" 320x240)
  const int leftX = 10;
  const int rightX = 180;
  const int leftColumnWidth = rightX - leftX - 10;
  const int rightColumnWidth = 320 - rightX - 10;
  const int lineH = 24;
  int y = 60;

  tft.setFreeFont(&FreeSans9pt7b);

  // Line 1: Account + Amount Received
  printVoidPaymentField(String(F("Account: ")), currentBill.accountNo,
                        leftX, y, leftColumnWidth, COLOR_LABEL, COLOR_TEXT);
  printVoidPaymentField(String(F("Received: P")),
                        String(currentTransaction.cash_received, 2),
                        rightX, y, rightColumnWidth, COLOR_LABEL, COLOR_AMOUNT);

  // Line 2: Name + Change
  y += lineH;
  printVoidPaymentField(String(F("Name: ")), currentBill.customerName,
                        leftX, y, leftColumnWidth, COLOR_LABEL, COLOR_TEXT);
  printVoidPaymentField(String(F("Change: P")),
                        String(currentTransaction.change, 2),
                        rightX, y, rightColumnWidth, COLOR_LABEL, COLOR_AMOUNT);

  // Line 3: Type + Date
  y += lineH;
  String typeDisplay = currentBill.customerType;
  typeDisplay.toLowerCase();
  if (typeDisplay == "communal faucet") {
    typeDisplay = "Communal";
  }
  printVoidPaymentField(String(F("Type: ")), typeDisplay,
                        leftX, y, leftColumnWidth, COLOR_LABEL, COLOR_TEXT);

  // Parse transaction_date, assume YYYY-MM-DD HH:MM:SS
  String dateStr = currentTransaction.transaction_date;
  String displayDate;
  if (dateStr.length() >= 10) {
    displayDate = dateStr.substring(5, 7) + "/" +
                  dateStr.substring(8, 10) + "/" +
                  dateStr.substring(2, 4);
  }
  printVoidPaymentField(String(F("Date: ")), displayDate,
                        rightX, y, rightColumnWidth, COLOR_LABEL, COLOR_TEXT);

  y += lineH;
  printVoidPaymentField(
      String(F("Billing Period: ")),
      formatBillingPeriod(currentBill.billDate, currentBill.readingDateTime, now),
      leftX, y + lineH, 320 - leftX - 10, COLOR_LABEL, COLOR_TEXT);
  printVoidPaymentField(String(F("Usage: ")),
                        String(currentBill.usage) + "m3",
                        rightX, y, rightColumnWidth, COLOR_LABEL, COLOR_AMOUNT);

  tft.setFreeFont(&FreeSans9pt7b);
  tft.setTextColor(COLOR_LABEL);
  tft.setCursor(70, 220);
  tft.println(F("Press D to Void   C to Cancel"));
}

#endif // VOID_PAYMENT_SCREEN_H
