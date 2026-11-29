#ifndef KEYPAD_MANAGER_H
#define KEYPAD_MANAGER_H

#include <Adafruit_MCP23X17.h>
#include "configuration/config.h"
#include "../database/readings_database.h"
#include "../database/customers_database.h"
#include "../database/barangay_database.h"
#include "../database/bill_database.h"
#include "../database/bill_transactions_database.h"
#include "../printer/ble_printer_test.h"
#include "../printer/receipt_printer.h"
#include "../screens/warning_screen.h"
#include <SD.h>

// ===== EXTERNAL FROM CUSTOMERS DATABASE =====
extern Customer* currentCustomer;

// Forward declarations for workflow and display functions (defined in main .ino and workflow_manager.h)
void handleKeypadInput(char key);
void displayBillOnTFT();
void printBill();
void showWelcomeScreen();
void displayEnterAccountScreen();
void displayEditPreviousScreen();
void displayCustomerInfo();
void displayEnterReadingScreen();
void displayBillCalculated();
void displayEnterPaymentScreen();
void displayPaymentSummary();
void displayPaymentConfirmation();
void processAccountNumberEntry();
void processReadingEntry();
void resetWorkflow();
void displayMenuScreen();
void displayAboutScreen();
void displaySetDateTimeScreen();
void displaySystemToolsScreen();
void displayResetProfilePinScreen();
void displayVoidReadingScreen();
void displayExtraScreen();
void displayPrinterSelectScreen();
void displayViewRateScreen();
void displayPrinterStatusScreen();
void startParallelPrintingJob(void (*job)());
void waitForPrintCompletion();

// External variables from workflow_manager.h
extern WorkflowState currentState;
extern String inputBuffer;
extern int selectedCustomerIndex;
extern unsigned long currentReading;
extern bool isPaymentFlow;
extern bool isVoidFlow;
extern bool isEditPreviousFlow;
extern float paymentAmount;

extern bool isVoidReadingFlow;

// Keypad setup
char keys[KEYPAD_ROWS][KEYPAD_COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

// MCP23017 pins for keypad
// Rows: GPA0-GPA3, Columns: GPA4-GPA7

constexpr bool KEYPAD_SCANNING_ENABLED = true;

// ===== KEYPAD SCANNING FUNCTION =====
char getKey() {
  if (!KEYPAD_SCANNING_ENABLED) {
    static bool keypadDisabledLogged = false;
    if (!keypadDisabledLogged) {
      Serial.println(F("[Keypad] Scanning temporarily disabled"));
      keypadDisabledLogged = true;
    }
    return '\0';
  }

  if (!g_mcpReady) {
    return '\0';
  }

  const uint32_t releaseTimeoutMs = 300;

  // Set columns as outputs HIGH, rows as inputs with pullup
  for (int c = 0; c < KEYPAD_COLS; c++) {
    mcp.pinMode(KEYPAD_COL_PINS[c], OUTPUT);
    mcp.digitalWrite(KEYPAD_COL_PINS[c], HIGH);
  }
  for (int r = 0; r < KEYPAD_ROWS; r++) {
    mcp.pinMode(KEYPAD_ROW_PINS[r], INPUT_PULLUP);
  }

  // Scan for press
  for (int c = 0; c < KEYPAD_COLS; c++) {
    mcp.digitalWrite(KEYPAD_COL_PINS[c], LOW);
    delay(1);  // Small delay for stability
    for (int r = 0; r < KEYPAD_ROWS; r++) {
      if (mcp.digitalRead(KEYPAD_ROW_PINS[r]) == LOW) {
        // Debounce
        delay(10);
        if (mcp.digitalRead(KEYPAD_ROW_PINS[r]) == LOW) {
          // Wait for release
          unsigned long pressedAt = millis();
          while (true) {
            bool released = true;
            for (int cc = 0; cc < KEYPAD_COLS; cc++) {
              mcp.digitalWrite(KEYPAD_COL_PINS[cc], LOW);
              for (int rr = 0; rr < KEYPAD_ROWS; rr++) {
                if (mcp.digitalRead(KEYPAD_ROW_PINS[rr]) == LOW) {
                  released = false;
                  break;
                }
              }
              mcp.digitalWrite(KEYPAD_COL_PINS[cc], HIGH);
              if (!released) break;
            }
            if (released) break;
            if (millis() - pressedAt > releaseTimeoutMs) {
              static unsigned long lastWarnMs = 0;
              if (millis() - lastWarnMs > 5000) {
                Serial.println(F("[Keypad] Release timeout - possible stuck/noisy key"));
                lastWarnMs = millis();
              }
              for (int resetCol = 0; resetCol < KEYPAD_COLS; resetCol++) {
                mcp.digitalWrite(KEYPAD_COL_PINS[resetCol], HIGH);
              }
              return '\0';
            }
            delay(10);
          }
          mcp.digitalWrite(KEYPAD_COL_PINS[c], HIGH);
          return keys[r][c];
        }
      }
    }
    mcp.digitalWrite(KEYPAD_COL_PINS[c], HIGH);
  }
  return '\0';  // No key pressed
}

// ===== KEYPAD HANDLER WITH WORKFLOW =====
void handleKeypadInput(char key) {
  Serial.print(F("Key pressed: "));
  Serial.println(key);
  
  // Handle based on current workflow state
  if (currentState == STATE_WELCOME) {
    // On welcome screen, A opens menu, B starts billing, D starts payment
    if (key == 'A') {
      currentState = STATE_MENU;
      displayMenuScreen();
    }
    else if (key == 'B') {
      isPaymentFlow = false;
      currentState = STATE_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == 'D') {
      isPaymentFlow = true;
      currentState = STATE_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
  }
  else if (currentState == STATE_MENU) {
    // Menu navigation
    if (key == '1') {
      // About
      currentState = STATE_ABOUT;
      displayAboutScreen();
    }
    else if (key == '2') {
      // Printer Status
      currentState = STATE_PRINTER_STATUS;
      displayPrinterStatusScreen();
    }
    else if (key == '3') {
      currentState = STATE_SYSTEM_TOOLS;
      displaySystemToolsScreen();
    }
    else if (key == '4') {
      // Restart
      tft.fillScreen(COLOR_BG);
      tft.setTextColor(TFT_RED);
      tft.setCursor(35, 50);
      tft.println(F("Restarting..."));
      delay(1000);
      ESP.restart();
    }
    else if (key == '5') {
      // Printer Test
      tft.fillScreen(COLOR_BG);
      tft.setTextColor(COLOR_HEADER);
      tft.setCursor(8, 40);
      tft.println(F("Sending sample bill"));
      tft.setCursor(18, 55);
      tft.println(F("to BLE slave..."));

      if (printSampleBillViaBleSlave()) {
        tft.setTextColor(TFT_GREEN);
        tft.setCursor(22, 80);
        tft.println(F("Slave print sent"));
      } else {
        tft.setTextColor(TFT_RED);
        tft.setCursor(15, 80);
        tft.println(F("BLE slave offline"));
        tft.setTextColor(COLOR_TEXT);
        tft.setCursor(8, 96);
        tft.println(F("Wait for connection"));
      }

      delay(2000);
      displayMenuScreen();
    }
    else if (key == 'C' || key == '#') {
      // Exit menu
      resetWorkflow();
    }
  }
  else if (currentState == STATE_SYSTEM_TOOLS) {
    if (key == '1') {
      currentState = STATE_SET_DATETIME;
      inputBuffer = "";
      displaySetDateTimeScreen();
    }
    else if (key == '2') {
      // Edit Previous Reading
      isPaymentFlow = false;
      isVoidFlow = false;
      isEditPreviousFlow = true;
      currentState = STATE_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == '3') {
      // Void payments
      isVoidFlow = true;
      currentState = STATE_VOID_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == '4') {
      currentState = STATE_EXTRA;
      displayExtraScreen();
    }
    else if (key == '5') {
      isVoidFlow = false;
      isVoidReadingFlow = true;
      currentState = STATE_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == '6') {
      if (startWirelessSync()) {
        currentState = STATE_WIRELESS_SYNC;
        displayWirelessSyncScreen();
      } else {
        displayWarningScreen(F("WI-FI UNAVAILABLE"), String("Unable to start hotspot"), String("Try restarting device"), F("Press C to return"));
      }
    }
    else if (key == 'C' || key == '#') {
      currentState = STATE_MENU;
      displayMenuScreen();
    }
  }
  else if (currentState == STATE_EXTRA) {
    if (key == '1') {
      currentState = STATE_RESET_PROFILE_PIN;
      inputBuffer = "";
      displayResetProfilePinScreen();
    }
    else if (key == '2') {
      currentState = STATE_PRINTER_SELECT;
      displayPrinterSelectScreen();
    }
    else if (key == 'C' || key == '#') {
      currentState = STATE_SYSTEM_TOOLS;
      displaySystemToolsScreen();
    }
  }
  else if (currentState == STATE_PRINTER_SELECT) {
    if (key >= '1' && key <= '4') {
      if (savePrinterProfile(key)) {
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(TFT_GREEN);
        tft.setCursor(30, 80);
        tft.println(F("Printer selected"));
        tft.setTextColor(COLOR_TEXT);
        tft.setCursor(30, 110);
        tft.println(g_printerName);
        delay(1200);
        currentState = STATE_EXTRA;
        displayExtraScreen();
      }
    }
    else if (key == 'C' || key == '#') {
      currentState = STATE_EXTRA;
      displayExtraScreen();
    }
  }
  else if (currentState == STATE_RESET_PROFILE_PIN) {
    if (key >= '0' && key <= '9' && inputBuffer.length() < 4) {
      inputBuffer += key;
      displayResetProfilePinScreen();
    }
    else if (key == 'B') {
      inputBuffer = "";
      displayResetProfilePinScreen();
    }
    else if (key == 'D') {
      if (inputBuffer == "0000") {
        clearDeviceProfile();
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(TFT_GREEN);
        tft.setCursor(30, 80);
        tft.println(F("Profile reset"));
        tft.setTextColor(COLOR_TEXT);
        tft.setCursor(20, 110);
        tft.println(F("Restarting setup..."));
        delay(1500);
        ESP.restart();
      } else {
        displayWarningScreen(F("INVALID PIN"),
                             String("Incorrect security PIN"),
                             String("Try again."),
                             F("Press C to cancel"));
        delay(1500);
        inputBuffer = "";
        displayResetProfilePinScreen();
      }
    }
    else if (key == 'C' || key == '#') {
      inputBuffer = "";
      currentState = STATE_SYSTEM_TOOLS;
      displaySystemToolsScreen();
    }
  }
  else if (currentState == STATE_VOID_READING) {
    if (key == 'D') {
      const VoidReadingResult result = currentCustomer
        ? voidLatestReadingForCustomer(currentCustomer->customer_id)
        : VoidReadingResult::NoReading;
      if (result == VoidReadingResult::Voided) {
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(TFT_GREEN);
        tft.setCursor(35, 80);
        tft.println(F("Reading voided"));
        tft.setTextColor(COLOR_TEXT);
        tft.setCursor(25, 110);
        tft.println(F("Previous meter restored"));
        delay(1500);
      } else {
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(TFT_RED);
        tft.setCursor(25, 80);
        tft.println(F("Cannot void reading"));
        tft.setTextColor(COLOR_LABEL);
        tft.setCursor(25, 110);
        switch (result) {
          case VoidReadingResult::ProtectedPayment:
            tft.println(F("Bill has payment history"));
            break;
          case VoidReadingResult::NoReading:
            tft.println(F("No reading found"));
            break;
          default:
            tft.println(F("Database error. Check log."));
            break;
        }
        delay(1800);
      }
      resetWorkflow();
    }
    else if (key == 'C' || key == '#') {
      resetWorkflow();
    }
  }
  else if (currentState == STATE_ABOUT) {
    // About screen
    if (key == 'C') {
      currentState = STATE_MENU;
      displayMenuScreen();
    }
  }
  else if (currentState == STATE_SET_DATETIME) {
    if (key >= '0' && key <= '9' && inputBuffer.length() < 14) {
      inputBuffer += key;
      displaySetDateTimeScreen();
    }
    else if (key == 'B') {
      inputBuffer = "";
      displaySetDateTimeScreen();
    }
    else if (key == 'D') {
      if (inputBuffer.length() != 14) {
        displayWarningScreen(F("INVALID DATE/TIME"),
                             String("Enter all 14 digits"),
                             String("YYYYMMDDHHMMSS"),
                             F("Press C to cancel"));
        delay(2000);
        displaySetDateTimeScreen();
      } else {
        int year = inputBuffer.substring(0, 4).toInt();
        int month = inputBuffer.substring(4, 6).toInt();
        int day = inputBuffer.substring(6, 8).toInt();
        int hour = inputBuffer.substring(8, 10).toInt();
        int minute = inputBuffer.substring(10, 12).toInt();
        int second = inputBuffer.substring(12, 14).toInt();
        DateTime dateTime(year, month, day, hour, minute, second);

        if (!dateTime.isValid() || year < 2000 || year > 2099
            || dateTime.year() != year || dateTime.month() != month
            || dateTime.day() != day || hour > 23 || minute > 59 || second > 59) {
          displayWarningScreen(F("INVALID DATE/TIME"),
                               String("Please check the values"),
                               String("and try again."),
                               F("Press C to cancel"));
          delay(2000);
          displaySetDateTimeScreen();
        } else {
          const bool wasBootRtcConfiguration = g_rtcNeedsConfiguration;
          rtc.adjust(dateTime);
          g_rtcNeedsConfiguration = false;
          tft.fillScreen(COLOR_BG);
          tft.setTextColor(TFT_GREEN);
          tft.setCursor(35, 80);
          tft.println(F("Date/time saved"));
          delay(1500);
          inputBuffer = "";
          if (wasBootRtcConfiguration) {
            currentState = STATE_WELCOME;
            showWelcomeScreen();
          } else {
            currentState = STATE_MENU;
            displayMenuScreen();
          }
        }
      }
    }
    else if (key == 'C') {
      inputBuffer = "";
      if (g_rtcNeedsConfiguration) {
        displaySetDateTimeScreen();
      } else {
        currentState = STATE_MENU;
        displayMenuScreen();
      }
    }
  }
  else if (currentState == STATE_ENTER_ACCOUNT) {
    // Entering account number
    if (key >= '0' && key <= '9') {
      inputBuffer += key;
      displayEnterAccountScreen();
    }
    else if (key == 'D') {  // Confirm account
      // Format account number with barangay prefix
      String prefix = getCurrentBarangayPrefix();
      String accountNum = inputBuffer;
      // Pad with leading zero if needed to make 3 digits
      while (accountNum.length() < 3) {
        accountNum = "0" + accountNum;
      }
      String fullAccount = prefix + "-" + accountNum;
      selectedCustomerIndex = findCustomerByAccount(fullAccount);
      processAccountNumberEntry();
    }
    else if (key == 'B') {  // Clear
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == 'C') {  // Cancel - go back to welcome
      resetWorkflow();
    }
  }
  else if (currentState == STATE_ACCOUNT_FOUND) {
    // Customer info displayed
    if (key == 'D') {  // Proceed to reading
      if (currentCustomer != nullptr && hasReadingThisMonth(currentCustomer->customer_id)) {
        bool billRetrieved = getBillForCustomer(currentCustomer->account_no);
        if (billRetrieved && (currentBill.status.equalsIgnoreCase("paid") || currentBill.amountPaid > 0.01f)) {
          displayWarningScreen(F("BILL HAS PAYMENT"),
                               String("Void bill/payment first"),
                               String("before continuing."),
                               F("Press C to cancel"));
          delay(1800);
          displayCustomerInfo();
          return;
        }
      }

      currentState = STATE_ENTER_READING;
      inputBuffer = "";
      displayEnterReadingScreen();
    }
    else if (key == 'A') {  // Reprint latest bill for this month
      if (currentCustomer == nullptr || !hasReadingThisMonth(currentCustomer->customer_id)) {
        displayWarningScreen(F("NO READING"),
                             String("No reading this month"),
                             String("to reprint."),
                             F("Press C to cancel"));
        delay(1500);
        displayCustomerInfo();
        return;
      }

      if (!getBillForCustomer(currentCustomer->account_no)) {
        displayWarningScreen(F("NO BILL FOUND"),
                             String("Cannot load latest bill"),
                             String("for this account."),
                             F("Press C to cancel"));
        delay(1500);
        displayCustomerInfo();
        return;
      }

      Serial.println(F("Starting reprint job..."));
      currentState = STATE_PRINTING;

      incrementPrintCount();
      blePrepareForPrint(8000);
      startParallelPrinting();
      waitForPrintCompletion();

      Serial.println(F("Reprint workflow complete."));

      deselectTftSelectSd();
      SD.remove("/temp_reading_date.txt");
      Serial.println(F("Temp reading date removed from SD"));

      delay(500);
      resetWorkflow();
    }
    else if (key == 'C') {  // Cancel and go back
      resetWorkflow();
    }
  }
  else if (currentState == STATE_EDIT_PREVIOUS) {
    if (key >= '0' && key <= '9') {
      inputBuffer += key;
      displayEditPreviousScreen();
    }
    else if (key == 'D') {
      if (currentCustomer == nullptr) {
        displayWarningScreen(F("NO CUSTOMER"), String("No customer loaded"), String("Try again."), F("Press C to cancel"));
        delay(1200);
        resetWorkflow();
        return;
      }

      if (inputBuffer.length() == 0) {
        displayWarningScreen(F("INVALID VALUE"), String("Enter new previous"), String("reading first."), F("Press B to clear"));
        delay(1200);
        displayEditPreviousScreen();
        return;
      }

      unsigned long newPrevious = inputBuffer.toInt();
      if (newPrevious == currentCustomer->previous_reading) {
        displayWarningScreen(F("NO CHANGE"), String("Previous reading is"), String("already the same."), F("Press C to cancel"));
        delay(1200);
        displayEditPreviousScreen();
        return;
      }

      updateCustomerPreviousReading(currentCustomer->customer_id, newPrevious);
      currentCustomer->previous_reading = newPrevious;
      correctPreviousReading = newPrevious;

      tft.fillScreen(COLOR_BG);
      tft.setTextColor(TFT_GREEN);
      tft.setCursor(20, 50);
      tft.println(F("Previous updated"));
      tft.setTextColor(COLOR_TEXT);
      tft.setCursor(20, 75);
      tft.println(currentCustomer->account_no);
      tft.setCursor(20, 95);
      tft.println(currentCustomer->customer_name);
      tft.setCursor(20, 120);
      tft.print(F("New Previous: "));
      tft.println(newPrevious);
      delay(1600);
      resetWorkflow();
    }
    else if (key == 'B') {
      inputBuffer = "";
      displayEditPreviousScreen();
    }
    else if (key == 'C') {
      resetWorkflow();
    }
  }
  else if (currentState == STATE_ENTER_READING) {
    // Entering meter reading
    if (key >= '0' && key <= '9') {
      inputBuffer += key;
      displayEnterReadingScreen();
    }
    else if (key == 'D') {  // Confirm reading
      processReadingEntry();
    }
    else if (key == 'B') {  // Clear input
      inputBuffer = "";
      displayEnterReadingScreen();
    }
    else if (key == 'C') {  // Cancel - go back
      resetWorkflow();
    }
  }
  else if (currentState == STATE_BILL_CALCULATED) {
    // Bill ready to print
    if (key == 'D') {  // Print bill
      Serial.println(F("Starting print job..."));
      currentState = STATE_PRINTING;

      // Track print count for device info
      incrementPrintCount();

      // Prepare BLE on the main workflow thread before the background print task starts.
      // This avoids initializing the BLE stack inside the printer FreeRTOS task.
      blePrepareForPrint(8000);
      
      // Start printing and animation in parallel using FreeRTOS
      startParallelPrinting();
      
      // Wait for both tasks to complete
      waitForPrintCompletion();
      
      Serial.println(F("Print workflow complete."));
      
      // Remove temp reading date file
      deselectTftSelectSd();
      SD.remove("/temp_reading_date.txt");
      Serial.println(F("Temp reading date removed from SD"));
      
      delay(500);
      resetWorkflow();
    }
    else if (key == 'C') {  // Cancel
      resetWorkflow();
    }
  }
  else if (currentState == STATE_VIEW_RATE) {
    // Viewing current rate
    if (key == 'C') {
      // Exit to menu
      currentState = STATE_MENU;
      displayMenuScreen();
    }
  }
  else if (currentState == STATE_PRINTER_STATUS) {
    if (key == 'D') {
      // Refresh status from slave
      displayPrinterStatusScreen();
    }
    else if (key == 'C' || key == '#') {
      currentState = STATE_MENU;
      displayMenuScreen();
    }
  }
  else if (currentState == STATE_ENTER_PAYMENT) {
    // Entering payment amount
    if ((key >= '0' && key <= '9') || key == '.') {
      inputBuffer += key;
      displayEnterPaymentScreen();
    }
    else if (key == 'D') {  // Confirm payment
      if (inputBuffer.length() == 0) {
        displayWarningScreen(F("INVALID PAYMENT"),
                             String("Enter payment amount"),
                             String(""),
                             F("Press B to clear"));
        delay(1200);
        displayEnterPaymentScreen();
        return;
      }

      paymentAmount = inputBuffer.toFloat();
      if (paymentAmount <= 0.0f) {
        displayWarningScreen(F("INVALID PAYMENT"),
                             String("Amount must be > 0"),
                             String(""),
                             F("Press B to clear"));
        delay(1200);
        displayEnterPaymentScreen();
        return;
      }

      // Rule: do not accept underpayment. Overpay is allowed (we return change).
      // Use cents to avoid float comparison issues.
      long dueCents = lroundf(currentBill.balanceDue * 100.0f);
      long payCents = lroundf(paymentAmount * 100.0f);

      if (payCents < dueCents) {
        displayWarningScreen(F("INSUFFICIENT"),
                             String("Payment is less than") + String(" total due"),
                             String("Balance Due: P") + String(currentBill.balanceDue, 2),
                             F("B-Clear  C-Cancel"));
        delay(1500);
        displayEnterPaymentScreen();
        return;
      }

      currentState = STATE_PAYMENT_CONFIRMATION;
      displayPaymentConfirmation();
    }
    else if (key == 'B') {  // Clear input
      inputBuffer = "";
      displayEnterPaymentScreen();
    }
    else if (key == 'C') {  // Cancel - go back to account entry
      currentState = STATE_ENTER_ACCOUNT;
      inputBuffer = "";
      displayEnterAccountScreen();
    }
  }
  else if (currentState == STATE_PAYMENT_SUMMARY) {
    // Payment summary showing bill details
    if (key == 'D') {  // Pay or Print
      if (currentBill.status.equalsIgnoreCase("paid")) {
        // Already paid, re-print receipt
        // Load the latest transaction for this bill
        BillTransaction latestTxn;
        if (getLatestTransactionForBill(currentBill.refNumber, latestTxn)) {
          // Populate receipt data from current bill + transaction
          currentReceipt.receiptNumber = currentBill.refNumber;
          currentReceipt.paymentDateTime = latestTxn.transaction_date;
          currentReceipt.billRefNumber = currentBill.refNumber;
          currentReceipt.billDate = currentBill.billDate;

          currentReceipt.customerName = currentBill.customerName;
          currentReceipt.accountNo = currentBill.accountNo;
          currentReceipt.customerType = currentBill.customerType;
          currentReceipt.address = currentBill.address;
          currentReceipt.barangay = currentBill.barangay;
          currentReceipt.collector = currentBill.collector;
          if (currentReceipt.collector.length() == 0) {
            currentReceipt.collector = g_collectorName;
          }

          currentReceipt.prevReading = currentBill.prevReading;
          currentReceipt.currReading = currentBill.currReading;
          currentReceipt.usage = currentBill.usage;

          currentReceipt.rate = currentBill.rate;
          currentReceipt.subtotal = currentBill.subtotal;
          currentReceipt.deductions = currentBill.deductions;
          currentReceipt.penalty = currentBill.penalty;
          currentReceipt.total = currentBill.total;

          currentReceipt.amountPaid = latestTxn.cash_received;
          currentReceipt.change = latestTxn.change;

          // Prepare BLE before starting the printer task.
          blePrepareForPrint(8000);

          // Print receipt
          startParallelPrintingJob(printReceipt);
          waitForPrintCompletion();

          // Track print count for device info
          incrementPrintCount();

          tft.fillScreen(COLOR_BG);
          tft.setTextColor(TFT_GREEN);
          tft.setCursor(30, 50);
          tft.println(F("Receipt Re-printed"));
          delay(1500);
          resetWorkflow();
        } else {
          tft.fillScreen(COLOR_BG);
          tft.setTextColor(ST77XX_RED);
          tft.setCursor(30, 50);
          tft.println(F("No transaction found"));
          tft.setCursor(30, 70);
          tft.println(F("Cannot re-print"));
          delay(2000);
          resetWorkflow();
        }
      } else {
        // Not paid, proceed to payment
        currentState = STATE_ENTER_PAYMENT;
        inputBuffer = "";
        displayEnterPaymentScreen();
      }
    }
    else if (key == 'C') {  // Cancel
      resetWorkflow();
    }
  }
  else if (currentState == STATE_PAYMENT_CONFIRMATION) {
    // Payment confirmation
    if (key == 'D') {  // Print receipt and save transaction
      float changeAmount = paymentAmount - currentBill.balanceDue;
      if (changeAmount < 0.0f) changeAmount = 0.0f;

      bool saved = recordPaymentTransactionByBillRef(currentBill.refNumber, currentBill.balanceDue, paymentAmount, changeAmount);
      if (saved) {
        Serial.println(F("Payment transaction saved successfully"));
      } else {
        Serial.println(F("Failed to save payment transaction"));
      }

      // Populate receipt data from current bill + payment
      currentReceipt.receiptNumber = currentBill.refNumber;
      currentReceipt.paymentDateTime = getCurrentDateTimeString();
      currentReceipt.billRefNumber = currentBill.refNumber;
      currentReceipt.billDate = currentBill.billDate;

      currentReceipt.customerName = currentBill.customerName;
      currentReceipt.accountNo = currentBill.accountNo;
      currentReceipt.customerType = currentBill.customerType;
      currentReceipt.address = currentBill.address;
      currentReceipt.barangay = currentBill.barangay;
      currentReceipt.collector = currentBill.collector;
      if (currentReceipt.collector.length() == 0) {
        currentReceipt.collector = g_collectorName;
      }

      currentReceipt.prevReading = currentBill.prevReading;
      currentReceipt.currReading = currentBill.currReading;
      currentReceipt.usage = currentBill.usage;

      currentReceipt.rate = currentBill.rate;
      currentReceipt.subtotal = currentBill.subtotal;
      currentReceipt.deductions = currentBill.deductions;
      currentReceipt.penalty = currentBill.penalty;
      currentReceipt.total = currentBill.total;

      currentReceipt.amountPaid = paymentAmount;
      currentReceipt.change = changeAmount;

      // Prepare BLE before starting the printer task.
      blePrepareForPrint(8000);

      // Print receipt with loading screen (even if DB save failed, still allow printing)
      startParallelPrintingJob(printReceipt);
      waitForPrintCompletion();

      // Track print count for device info
      incrementPrintCount();

      tft.fillScreen(COLOR_BG);
      tft.setTextColor(saved ? TFT_GREEN : TFT_YELLOW);
      tft.setCursor(30, 50);
      tft.println(saved ? F("Receipt Printed") : F("Receipt Printed"));
      tft.setCursor(30, 70);
      tft.println(saved ? F("Transaction Saved") : F("Txn Save Failed"));
      delay(1500);
      resetWorkflow();
    }
    else if (key == 'C') {  // Cancel
      resetWorkflow();
    }
  }
  else if (currentState == STATE_VOID_ENTER_ACCOUNT) {
    // Entering account number for void
    if (key >= '0' && key <= '9') {
      inputBuffer += key;
      displayEnterAccountScreen();
    }
    else if (key == 'D') {  // Confirm account
      // Format account number with barangay prefix
      String prefix = getCurrentBarangayPrefix();
      String accountNum = inputBuffer;
      // Pad with leading zero if needed to make 3 digits
      while (accountNum.length() < 3) {
        accountNum = "0" + accountNum;
      }
      String fullAccount = prefix + "-" + accountNum;
      selectedCustomerIndex = findCustomerByAccount(fullAccount);
      processAccountNumberEntry();
    }
    else if (key == 'B') {  // Clear
      inputBuffer = "";
      displayEnterAccountScreen();
    }
    else if (key == 'C') {  // Cancel - go back to menu
      resetWorkflow();
    }
  }
  else if (currentState == STATE_VOID_DISPLAY_TRANSACTION) {
    // Displaying transaction details for void
    if (key == 'D') {  // Void payment
      if (currentTransaction.bill_transaction_id <= 0) {
        resetWorkflow();
        return;
      }
      bool voided = voidPaymentTransaction(currentTransaction.bill_transaction_id);
      if (voided) {
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(TFT_GREEN);
        tft.setCursor(50, 50);
        tft.println(F("Payment voided successfully"));
        delay(2000);
      } else {
        tft.fillScreen(COLOR_BG);
        tft.setTextColor(ST77XX_RED);
        tft.setCursor(50, 50);
        tft.println(F("Failed to void payment"));
        delay(2000);
      }
      resetWorkflow();
    }
    else if (key == 'C') {  // Cancel
      resetWorkflow();
    }
  }
}


#endif  // KEYPAD_MANAGER_H
