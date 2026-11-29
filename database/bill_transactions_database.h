#ifndef BILL_TRANSACTIONS_DATABASE_H
#define BILL_TRANSACTIONS_DATABASE_H

#include "../configuration/config.h"
#include <Arduino.h>
#include <vector>
#include <sqlite3.h>
#include "device_info.h"      // getDeviceUID(), getCurrentDateTimeString()

// ===== RECEIPT DATA (used by receipt_printer + payment flow) =====
struct ReceiptData {
  String receiptNumber;
  String paymentDateTime;
  String billDate;

  String customerName;
  String accountNo;
  String customerType;
  String address;
  String barangay;
  String collector;

  unsigned long prevReading;
  unsigned long currReading;
  unsigned long usage;

  float rate;
  float subtotal;
  float deductions;
  float penalty;
  float total;

  float amountPaid;
  float change;

  String billRefNumber;
};

// extern ReceiptData currentReceipt;

static int getBillIdByReferenceNumber(const String& billRef) {
  const char* sql = "SELECT bill_id FROM bills WHERE reference_number = ? LIMIT 1;";
  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare getBillIdByReferenceNumber: "));
    Serial.println(sqlite3_errmsg(db));
    return 0;
  }

  sqlite3_bind_text(stmt, 1, billRef.c_str(), -1, SQLITE_TRANSIENT);

  int billId = 0;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    billId = sqlite3_column_int(stmt, 0);
  }
  sqlite3_finalize(stmt);
  return billId;
}

static bool markBillPaidById(int billId) {
  const char* sql = "UPDATE bills SET status = 'Paid', synced = 0, last_sync = NULL, updated_at = ? WHERE bill_id = ?;";
  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare markBillPaidById: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  String nowStr = getCurrentDateTimeString();
  sqlite3_bind_text(stmt, 1, nowStr.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 2, billId);

  rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) return false;
  sqlite3_stmt* balance = nullptr;
  if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO bill_payment_balances (bill_id, amount_paid, balance_due) SELECT bill_id, total_due, 0 FROM bills WHERE bill_id = ?;", -1, &balance, nullptr) != SQLITE_OK) return false;
  sqlite3_bind_int(balance, 1, billId);
  rc = sqlite3_step(balance);
  sqlite3_finalize(balance);
  return rc == SQLITE_DONE;
}

static bool markBillPendingById(int billId) {
  const char* sql = "UPDATE bills SET status = 'Pending', synced = 0, last_sync = NULL, updated_at = ? WHERE bill_id = ?;";
  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare markBillPendingById: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  String nowStr = getCurrentDateTimeString();
  sqlite3_bind_text(stmt, 1, nowStr.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 2, billId);

  rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) return false;
  sqlite3_stmt* balance = nullptr;
  if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO bill_payment_balances (bill_id, amount_paid, balance_due) SELECT bill_id, 0, total_due FROM bills WHERE bill_id = ?;", -1, &balance, nullptr) != SQLITE_OK) return false;
  sqlite3_bind_int(balance, 1, billId);
  rc = sqlite3_step(balance);
  sqlite3_finalize(balance);
  return rc == SQLITE_DONE;
}

static bool purgeBillsAndTransactionsByCreatedDate(const char* ymd, int& deletedBills, int& deletedTransactions, int& deletedReadings) {
  deletedBills = 0;
  deletedTransactions = 0;
  deletedReadings = 0;

  if (!db || !ymd || strlen(ymd) != 10) {
    return false;
  }

  String datePrefix = String(ymd) + "%";
  char* errMsg = nullptr;
  int rc = sqlite3_exec(db, "BEGIN;", nullptr, nullptr, &errMsg);
  if (rc != SQLITE_OK) {
    if (errMsg) sqlite3_free(errMsg);
    return false;
  }

  const char* deleteTransactionsSql = "DELETE FROM bill_transactions WHERE created_at LIKE ?;";
  sqlite3_stmt* txnStmt = nullptr;
  rc = sqlite3_prepare_v2(db, deleteTransactionsSql, -1, &txnStmt, NULL);
  if (rc != SQLITE_OK) {
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_bind_text(txnStmt, 1, datePrefix.c_str(), -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(txnStmt);
  if (rc == SQLITE_DONE) {
    deletedTransactions = sqlite3_changes(db);
  } else {
    sqlite3_finalize(txnStmt);
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_finalize(txnStmt);

  const char* deleteBillsSql = "DELETE FROM bills WHERE created_at LIKE ?;";
  sqlite3_stmt* billStmt = nullptr;
  rc = sqlite3_prepare_v2(db, deleteBillsSql, -1, &billStmt, NULL);
  if (rc != SQLITE_OK) {
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_bind_text(billStmt, 1, datePrefix.c_str(), -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(billStmt);
  if (rc == SQLITE_DONE) {
    deletedBills = sqlite3_changes(db);
  } else {
    sqlite3_finalize(billStmt);
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_finalize(billStmt);

  const char* deleteReadingsSql = "DELETE FROM readings WHERE created_at LIKE ?;";
  sqlite3_stmt* readingStmt = nullptr;
  rc = sqlite3_prepare_v2(db, deleteReadingsSql, -1, &readingStmt, NULL);
  if (rc != SQLITE_OK) {
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_bind_text(readingStmt, 1, datePrefix.c_str(), -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(readingStmt);
  if (rc == SQLITE_DONE) {
    deletedReadings = sqlite3_changes(db);
  } else {
    sqlite3_finalize(readingStmt);
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  sqlite3_finalize(readingStmt);

  rc = sqlite3_exec(db, "COMMIT;", nullptr, nullptr, &errMsg);
  if (rc != SQLITE_OK) {
    if (errMsg) sqlite3_free(errMsg);
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }

  return true;
}

// ===== BILL TRANSACTION DATA STRUCTURE =====
struct BillTransaction {
  int bill_transaction_id;
  int bill_id;
  String bill_reference_number;
  String type;  // e.g., "payment", "adjustment"
  String source;  // "Office" | "Device"
  float amount;
  float cash_received;
  float change;
  String transaction_date;
  String payment_method;
  String processed_by_device_uid;
  String notes;
  String created_at;
  String updated_at;
  bool synced;
  String last_sync;
};

// ===== BILL TRANSACTIONS DATABASE =====
std::vector<BillTransaction> billTransactions;
BillTransaction currentTransaction; // Global for current transaction display

static int loadBillTransactionCallback(void *data, int argc, char **argv, char **azColName) {
  BillTransaction bt;
  bt.bill_transaction_id = atoi(argv[0]);
  bt.bill_id = atoi(argv[1]);
  bt.bill_reference_number = argv[2] ? argv[2] : "";
  bt.type = argv[3] ? argv[3] : "";
  bt.source = argv[4] ? argv[4] : "";
  bt.amount = atof(argv[5]);
  bt.cash_received = atof(argv[6]);
  bt.change = atof(argv[7]);
  bt.transaction_date = argv[8] ? argv[8] : "";
  bt.payment_method = argv[9] ? argv[9] : "";
  bt.processed_by_device_uid = argv[10] ? argv[10] : "";
  bt.notes = argv[11] ? argv[11] : "";
  bt.created_at = argv[12] ? argv[12] : "";
  bt.updated_at = argv[13] ? argv[13] : "";
  bt.synced = atoi(argv[14]);
  bt.last_sync = argv[15] ? argv[15] : "";
  billTransactions.push_back(bt);
  return 0;
}

void loadBillTransactionsFromDB() {
  billTransactions.clear();
  const char *sql = "SELECT bill_transaction_id, bill_id, bill_reference_number, type, source, amount, cash_received, change, transaction_date, payment_method, processed_by_device_uid, notes, created_at, updated_at, synced, last_sync FROM bill_transactions ORDER BY bill_transaction_id;";
  sqlite3_exec(db, sql, loadBillTransactionCallback, NULL, NULL);
}

bool saveBillTransactionToDB(BillTransaction transaction) {
  const char* sql =
    "INSERT INTO bill_transactions ("
    "bill_id, bill_reference_number, type, source, amount, cash_received, change, "
    "transaction_date, payment_method, processed_by_device_uid, notes, created_at, updated_at, synced, last_sync"
    ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, NULL);";

  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare saveBillTransactionToDB: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  String nowStr = getCurrentDateTimeString();
  if (transaction.transaction_date.length() == 0) {
    transaction.transaction_date = nowStr;
  }

  // This code runs on the ESP32 device, so the transaction source is always Device.
  transaction.source = "Device";

  sqlite3_bind_int(stmt, 1, transaction.bill_id);
  sqlite3_bind_text(stmt, 2, transaction.bill_reference_number.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, transaction.type.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, transaction.source.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(stmt, 5, transaction.amount);
  sqlite3_bind_double(stmt, 6, transaction.cash_received);
  sqlite3_bind_double(stmt, 7, transaction.change);
  sqlite3_bind_text(stmt, 8, transaction.transaction_date.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 9, transaction.payment_method.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 10, transaction.processed_by_device_uid.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 11, transaction.notes.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 12, nowStr.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 13, nowStr.c_str(), -1, SQLITE_TRANSIENT);

  rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);

  Serial.print(F("Bill transaction save result: "));
  Serial.println(rc == SQLITE_DONE ? "OK" : "FAILED");
  return rc == SQLITE_DONE;
}

// Function to create a payment transaction
bool recordPaymentTransaction(int billId, String billRef, float amount, float cashReceived, float changeAmount) {
  BillTransaction bt;
  bt.bill_id = billId;
  bt.bill_reference_number = billRef;
  bt.type = "payment";
  bt.source = "Device";
  bt.amount = amount;
  bt.cash_received = cashReceived;
  bt.change = changeAmount;
  bt.transaction_date = getCurrentDateTimeString();
  bt.payment_method = "cash";
  bt.processed_by_device_uid = getDeviceUID();
  bt.notes = "Payment recorded via ESP32 device";
  
  bool ok = saveBillTransactionToDB(bt);
  if (ok) {
    (void)markBillPaidById(billId);
  }
  return ok;
}

// Convenience: record a cash payment by bill reference number (looks up bill_id internally)
bool recordPaymentTransactionByBillRef(const String& billRef, float amountDue, float cashReceived, float changeAmount) {
  int billId = getBillIdByReferenceNumber(billRef);
  if (billId <= 0) {
    Serial.print(F("Failed to find bill_id for ref: "));
    Serial.println(billRef);
    return false;
  }
  return recordPaymentTransaction(billId, billRef, amountDue, cashReceived, changeAmount);
}

// Get latest transaction for a bill (for voiding)
bool getLatestTransactionForBill(String billRef, BillTransaction& transaction) {
  const char* sql = "SELECT bill_transaction_id, bill_id, bill_reference_number, type, source, amount, cash_received, change, transaction_date, payment_method, processed_by_device_uid, notes, created_at, updated_at, synced, last_sync FROM bill_transactions WHERE bill_reference_number = ? ORDER BY created_at DESC, bill_transaction_id DESC LIMIT 1;";
  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare getLatestTransactionForBill: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  sqlite3_bind_text(stmt, 1, billRef.c_str(), -1, SQLITE_TRANSIENT);

  bool found = false;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    transaction.bill_transaction_id = sqlite3_column_int(stmt, 0);
    transaction.bill_id = sqlite3_column_int(stmt, 1);
    transaction.bill_reference_number = (const char*)sqlite3_column_text(stmt, 2);
    transaction.type = (const char*)sqlite3_column_text(stmt, 3);
    transaction.source = (const char*)sqlite3_column_text(stmt, 4);
    transaction.amount = sqlite3_column_double(stmt, 5);
    transaction.cash_received = sqlite3_column_double(stmt, 6);
    transaction.change = sqlite3_column_double(stmt, 7);
    transaction.transaction_date = (const char*)sqlite3_column_text(stmt, 8);
    transaction.payment_method = (const char*)sqlite3_column_text(stmt, 9);
    transaction.processed_by_device_uid = (const char*)sqlite3_column_text(stmt, 10);
    transaction.notes = (const char*)sqlite3_column_text(stmt, 11);
    transaction.created_at = (const char*)sqlite3_column_text(stmt, 12);
    transaction.updated_at = (const char*)sqlite3_column_text(stmt, 13);
    transaction.synced = sqlite3_column_int(stmt, 14);
    transaction.last_sync = (const char*)sqlite3_column_text(stmt, 15);
    // Only the newest event is eligible. If it is already a void, do not
    // fall back to an older payment transaction.
    found = String(transaction.type).equalsIgnoreCase("payment");
  }
  sqlite3_finalize(stmt);
  return found;
}

// ===== MARK ALL BILL TRANSACTIONS SYNCED =====
bool markAllBillTransactionsSynced() {
  const int batchSize = 200;
  const char* selectSql =
    "SELECT bill_transaction_id FROM bill_transactions "
    "WHERE synced = 0 ORDER BY bill_transaction_id LIMIT ?;";

  sqlite3_stmt* selectStmt;
  int rc = sqlite3_prepare_v2(db, selectSql, -1, &selectStmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare markAllBillTransactionsSynced: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  while (true) {
    std::vector<int> ids;
    ids.reserve(batchSize);

    sqlite3_bind_int(selectStmt, 1, batchSize);
    while ((rc = sqlite3_step(selectStmt)) == SQLITE_ROW) {
      ids.push_back(sqlite3_column_int(selectStmt, 0));
    }
    sqlite3_reset(selectStmt);
    sqlite3_clear_bindings(selectStmt);

    if (ids.empty()) {
      break;
    }

    String updateSql = "UPDATE bill_transactions SET synced = 1, last_sync = ?, updated_at = ? WHERE bill_transaction_id IN (";
    for (size_t i = 0; i < ids.size(); ++i) {
      if (i > 0) updateSql += ",";
      updateSql += "?";
    }
    updateSql += ");";

    sqlite3_stmt* updateStmt;
    rc = sqlite3_prepare_v2(db, updateSql.c_str(), -1, &updateStmt, NULL);
    if (rc != SQLITE_OK) {
      Serial.print(F("Failed to prepare markAllBillTransactionsSynced update: "));
      Serial.println(sqlite3_errmsg(db));
      sqlite3_finalize(selectStmt);
      return false;
    }

    String nowStr = getCurrentDateTimeString();
    sqlite3_bind_text(updateStmt, 1, nowStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(updateStmt, 2, nowStr.c_str(), -1, SQLITE_TRANSIENT);
    for (size_t i = 0; i < ids.size(); ++i) {
      sqlite3_bind_int(updateStmt, (int)i + 3, ids[i]);
    }

    rc = sqlite3_step(updateStmt);
    sqlite3_finalize(updateStmt);
    if (rc != SQLITE_DONE) {
      Serial.print(F("Failed to mark bill transactions as synced: "));
      Serial.println(sqlite3_errmsg(db));
      sqlite3_finalize(selectStmt);
      return false;
    }

    delay(5);
  }

  sqlite3_finalize(selectStmt);
  return true;
}

// ===== RESET BILL TRANSACTIONS SYNC STATUS (BATCHED) =====
bool resetBillTransactionsSyncStatusBatched(int batchSize) {
  const char* selectSql =
    "SELECT bill_transaction_id FROM bill_transactions "
    "WHERE synced = 1 ORDER BY bill_transaction_id LIMIT ?;";

  sqlite3_stmt* selectStmt;
  int rc = sqlite3_prepare_v2(db, selectSql, -1, &selectStmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare resetBillTransactionsSyncStatusBatched: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  while (true) {
    std::vector<int> ids;
    ids.reserve(batchSize);

    sqlite3_bind_int(selectStmt, 1, batchSize);
    while ((rc = sqlite3_step(selectStmt)) == SQLITE_ROW) {
      ids.push_back(sqlite3_column_int(selectStmt, 0));
    }
    sqlite3_reset(selectStmt);
    sqlite3_clear_bindings(selectStmt);

    if (ids.empty()) {
      break;
    }

    String updateSql = "UPDATE bill_transactions SET synced = 0, last_sync = NULL WHERE bill_transaction_id IN (";
    for (size_t i = 0; i < ids.size(); ++i) {
      if (i > 0) updateSql += ",";
      updateSql += "?";
    }
    updateSql += ");";

    sqlite3_stmt* updateStmt;
    rc = sqlite3_prepare_v2(db, updateSql.c_str(), -1, &updateStmt, NULL);
    if (rc != SQLITE_OK) {
      Serial.print(F("Failed to prepare resetBillTransactionsSyncStatusBatched update: "));
      Serial.println(sqlite3_errmsg(db));
      sqlite3_finalize(selectStmt);
      return false;
    }

    for (size_t i = 0; i < ids.size(); ++i) {
      sqlite3_bind_int(updateStmt, (int)i + 1, ids[i]);
    }

    rc = sqlite3_step(updateStmt);
    sqlite3_finalize(updateStmt);
    if (rc != SQLITE_DONE) {
      Serial.print(F("Failed to reset bill transactions sync status: "));
      Serial.println(sqlite3_errmsg(db));
      sqlite3_finalize(selectStmt);
      return false;
    }

    delay(5);
  }

  sqlite3_finalize(selectStmt);
  return true;
}

// Function to update transaction type (e.g., void a payment)
bool updateTransactionType(int transactionId, const String& newType) {
  const char* sql = "UPDATE bill_transactions SET type = ?, synced = 0, last_sync = NULL, updated_at = ? WHERE bill_transaction_id = ?;";
  sqlite3_stmt* stmt;
  int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
  if (rc != SQLITE_OK) {
    Serial.print(F("Failed to prepare updateTransactionType: "));
    Serial.println(sqlite3_errmsg(db));
    return false;
  }

  String nowStr = getCurrentDateTimeString();
  sqlite3_bind_text(stmt, 1, newType.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, nowStr.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 3, transactionId);

  rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

// Function to void a payment transaction
bool voidPaymentTransaction(int transactionId) {
  if (!db || transactionId <= 0) return false;
  if (sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
    Serial.printf("Void payment transaction begin failed: %s\n", sqlite3_errmsg(db));
    return false;
  }

  int billId = 0;
  String billRef;
  sqlite3_stmt* stmt = nullptr;
  int rc = sqlite3_prepare_v2(db,
      "SELECT bill_id, bill_reference_number FROM bill_transactions "
      "WHERE bill_transaction_id = ? AND LOWER(type) = 'payment' LIMIT 1;",
      -1, &stmt, nullptr);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, transactionId);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) {
    billId = sqlite3_column_int(stmt, 0);
    const char* reference = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    if (reference) billRef = reference;
  } else if (rc != SQLITE_DONE) {
    Serial.printf("Void payment lookup failed (%d): %s\n", rc, sqlite3_errmsg(db));
  }
  sqlite3_finalize(stmt);

  if (rc != SQLITE_ROW || billId <= 0 || billRef.length() == 0) {
    if (rc == SQLITE_DONE) Serial.println(F("Payment is missing or already voided"));
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }

  // Use the same simple lookup and ordering as the review screen. Keeping
  // these statements separate also reduces SQLite query memory on the ESP32.
  stmt = nullptr;
  rc = sqlite3_prepare_v2(db,
      "SELECT bill_transaction_id FROM bill_transactions WHERE bill_reference_number = ? "
      "ORDER BY created_at DESC, bill_transaction_id DESC LIMIT 1;",
      -1, &stmt, nullptr);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(stmt, 1, billRef.c_str(), -1, SQLITE_TRANSIENT);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  const bool isLatest = rc == SQLITE_ROW && sqlite3_column_int(stmt, 0) == transactionId;
  if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
    Serial.printf("Void payment latest lookup failed (%d): %s\n", rc, sqlite3_errmsg(db));
  }
  sqlite3_finalize(stmt);
  if (!isLatest) {
    Serial.println(F("Cannot void payment: transaction is not the latest"));
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }

  const char* updateSql =
      "UPDATE bill_transactions SET type = 'void', synced = 0, last_sync = NULL, updated_at = ? "
      "WHERE bill_transaction_id = ? AND LOWER(type) = 'payment';";
  stmt = nullptr;
  rc = sqlite3_prepare_v2(db, updateSql, -1, &stmt, nullptr);
  if (rc == SQLITE_OK) {
    const String now = getCurrentDateTimeString();
    sqlite3_bind_text(stmt, 1, now.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, transactionId);
    rc = sqlite3_step(stmt);
  }
  const bool transactionUpdated = rc == SQLITE_DONE && sqlite3_changes(db) == 1;
  sqlite3_finalize(stmt);
  if (!transactionUpdated || !markBillPendingById(billId)) {
    Serial.printf("Void payment update failed: %s\n", sqlite3_errmsg(db));
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }

  if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
    Serial.printf("Void payment commit failed: %s\n", sqlite3_errmsg(db));
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return false;
  }
  return true;
}

ReceiptData currentReceipt;

#endif // BILL_TRANSACTIONS_DATABASE_H
