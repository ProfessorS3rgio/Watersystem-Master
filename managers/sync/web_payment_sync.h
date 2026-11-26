#ifndef WEB_PAYMENT_SYNC_H
#define WEB_PAYMENT_SYNC_H

#include "../sync_transport.h"
#include "../../database/bill_transactions_database.h"
#include <ArduinoJson.h>
#include <math.h>

static int findBillIdForWebPayment(const String& billReference) {
  sqlite3_stmt* statement = nullptr;
  if (sqlite3_prepare_v2(db, "SELECT bill_id FROM bills WHERE reference_number = ? LIMIT 1;", -1, &statement, nullptr) != SQLITE_OK) return 0;
  sqlite3_bind_text(statement, 1, billReference.c_str(), -1, SQLITE_TRANSIENT);
  const int billId = sqlite3_step(statement) == SQLITE_ROW ? sqlite3_column_int(statement, 0) : 0;
  sqlite3_finalize(statement);
  return billId;
}

static bool ensureWebPaymentSchema() {
  if (!db) return false;

  char* error = nullptr;
  const char* createTransactions =
    "CREATE TABLE IF NOT EXISTS bill_transactions ("
    "bill_transaction_id INTEGER PRIMARY KEY, bill_id INTEGER, bill_reference_number TEXT, "
    "type TEXT, source TEXT, amount REAL, cash_received REAL, change REAL, transaction_date TEXT, "
    "payment_method TEXT, processed_by_device_uid TEXT, notes TEXT, created_at TEXT, updated_at TEXT, "
    "synced INTEGER DEFAULT 0, last_sync TEXT, "
    "FOREIGN KEY(bill_id) REFERENCES bills(bill_id), "
    "FOREIGN KEY(bill_reference_number) REFERENCES bills(reference_number));";
  const int createRc = sqlite3_exec(db, createTransactions, nullptr, nullptr, &error);
  if (createRc != SQLITE_OK) {
    Serial.printf("SQLite migration failed (bill_transactions table): %s\n", error ? error : sqlite3_errmsg(db));
    if (error) sqlite3_free(error);
    return false;
  }
  if (error) sqlite3_free(error);

  const char* createBalances = "CREATE TABLE IF NOT EXISTS bill_payment_balances (bill_id INTEGER PRIMARY KEY, amount_paid REAL NOT NULL DEFAULT 0, balance_due REAL NOT NULL DEFAULT 0);";
  if (sqlite3_exec(db, createBalances, nullptr, nullptr, &error) != SQLITE_OK) {
    Serial.printf("SQLite migration failed (bill_payment_balances table): %s\n", error ? error : sqlite3_errmsg(db));
    if (error) sqlite3_free(error);
    return false;
  }
  if (error) sqlite3_free(error);

  const char* createWebPaymentMap = "CREATE TABLE IF NOT EXISTS web_payment_sync (web_transaction_id INTEGER PRIMARY KEY, bill_transaction_id INTEGER NOT NULL, bill_reference_number TEXT NOT NULL, type TEXT NOT NULL, amount REAL NOT NULL);";
  if (sqlite3_exec(db, createWebPaymentMap, nullptr, nullptr, &error) != SQLITE_OK) {
    Serial.printf("SQLite migration failed (web_payment_sync table): %s\n", error ? error : sqlite3_errmsg(db));
    if (error) sqlite3_free(error);
    return false;
  }
  if (error) sqlite3_free(error);

  const char* backfill = "INSERT OR IGNORE INTO bill_payment_balances (bill_id, amount_paid, balance_due) SELECT bill_id, CASE WHEN LOWER(status) = 'paid' THEN total_due ELSE 0 END, CASE WHEN LOWER(status) = 'paid' THEN 0 ELSE total_due END FROM bills;";
  if (sqlite3_exec(db, backfill, nullptr, nullptr, &error) != SQLITE_OK) {
    Serial.printf("SQLite payment balance backfill failed: %s\n", error ? error : sqlite3_errmsg(db));
    if (error) sqlite3_free(error);
    return false;
  }
  if (error) sqlite3_free(error);
  return true;
}

static bool writeWebPaymentBalance(int billId, double amountPaid, double balanceDue) {
  // The row usually already exists. Update it in place, avoiding the implicit
  // delete that SQLite performs for INSERT OR REPLACE on a primary key.
  const char* statements[] = {
    "UPDATE bill_payment_balances SET amount_paid = ?, balance_due = ? WHERE bill_id = ?;",
    "INSERT INTO bill_payment_balances (amount_paid, balance_due, bill_id) VALUES (?, ?, ?);",
  };
  const char* operations[] = {"update", "insert"};
  for (int i = 0; i < 2; ++i) {
    sqlite3_stmt* balance = nullptr;
    int rc = sqlite3_prepare_v2(db, statements[i], -1, &balance, nullptr);
    const char* phase = "prepare";
    if (rc == SQLITE_OK) {
      phase = "bind";
      rc = sqlite3_bind_double(balance, 1, amountPaid);
      if (rc == SQLITE_OK) rc = sqlite3_bind_double(balance, 2, balanceDue);
      if (rc == SQLITE_OK) rc = sqlite3_bind_int(balance, 3, billId);
      if (rc == SQLITE_OK) {
        phase = "step";
        rc = sqlite3_step(balance);
      }
    }

    if (rc != SQLITE_DONE) {
      // Capture the error before finalizing the statement or rolling back.
      syncOutput().printf("ERR|WEB_PAYMENT_BALANCE_FAILED|%s|%s|%d|%s\n",
                          operations[i], phase, rc, sqlite3_errmsg(db));
      sqlite3_finalize(balance);
      return false;
    }

    const bool written = sqlite3_changes(db) == 1;
    sqlite3_finalize(balance);
    if (written) return true;
  }
  syncOutput().println(F("ERR|WEB_PAYMENT_BALANCE_FAILED|no row written"));
  return false;
}

// Apply office payment/void transactions from the web system. The web
// transaction ID makes each chunk safe to retry if the ACK is lost.
bool handleUpsertWebPaymentsJsonChunk(String payload) {
  const int first = payload.indexOf('|');
  const int second = first >= 0 ? payload.indexOf('|', first + 1) : -1;
  if (first < 0 || second < 0 || !db) {
    syncOutput().println(F("ERR|BAD_WEB_PAYMENT_CHUNK"));
    return true;
  }

  const int chunkIndex = payload.substring(0, first).toInt();
  const int totalChunks = payload.substring(first + 1, second).toInt();
  const String json = payload.substring(second + 1);
  if (chunkIndex < 0 || totalChunks <= 0 || chunkIndex >= totalChunks) {
    syncOutput().println(F("ERR|BAD_WEB_PAYMENT_CHUNK"));
    return true;
  }

  DynamicJsonDocument doc(8192);
  if (deserializeJson(doc, json)) {
    syncOutput().println(F("ERR|WEB_PAYMENT_JSON_INVALID"));
    return true;
  }
  JsonArray payments = doc.as<JsonArray>();
  if (payments.isNull() || payments.size() == 0) {
    syncOutput().println(F("ERR|WEB_PAYMENT_CHUNK_EMPTY"));
    return true;
  }

  const String nowText = getCurrentDateTimeString();
  if (!ensureWebPaymentSchema()) {
    Serial.println(F("Web payment schema check failed; see SQLite migration error above."));
    syncOutput().println(F("ERR|WEB_PAYMENT_SCHEMA_NOT_READY"));
    return true;
  }
  if (sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
    syncOutput().println(F("ERR|WEB_PAYMENT_BUSY"));
    return true;
  }

  bool success = true;
  for (JsonObject payment : payments) {
    const long long webId = payment["web_transaction_id"] | 0LL;
    const String reference = payment["bill_reference_number"] | "";
    const String type = payment["type"] | "";
    const String status = payment["bill_status"] | "";
    const float amount = payment["amount"] | 0.0f;
    const float cashReceived = payment["cash_received"] | 0.0f;
    const float changeAmount = payment["change"] | 0.0f;
    const double amountPaid = payment["bill_amount_paid"] | -1.0;
    const double balanceDue = payment["bill_balance_due"] | -1.0;
    const bool hasBillAmounts = payment.containsKey("bill_charges") ||
      payment.containsKey("bill_penalty") || payment.containsKey("bill_total_due");
    const double charges = payment["bill_charges"] | -1.0;
    const double penalty = payment["bill_penalty"] | -1.0;
    const double totalDue = payment["bill_total_due"] | -1.0;
    const String transactionDate = payment["transaction_date"] | "";
    const String method = payment["payment_method"] | "cash";
    const String notes = payment["notes"] | "";

    const bool validType = type == "payment" || type == "void";
    const bool validStatus = status == "Paid" || status == "Partially Paid" || status == "Pending" || status == "Due" || status == "Void";
    if (webId <= 0 || reference.length() == 0 || !validType || !validStatus || amount < 0 ||
        !isfinite(amountPaid) || !isfinite(balanceDue) || amountPaid < 0 || balanceDue < 0 ||
        (hasBillAmounts && (!isfinite(charges) || !isfinite(penalty) || !isfinite(totalDue) ||
                            charges < 0 || penalty < 0 || totalDue < 0)) ||
        transactionDate.length() == 0) {
      success = false;
      syncOutput().println(F("ERR|WEB_PAYMENT_INVALID_ROW"));
      break;
    }

    const int billId = findBillIdForWebPayment(reference);
    if (billId <= 0) {
      success = false;
      syncOutput().print(F("ERR|WEB_PAYMENT_BILL_NOT_FOUND|"));
      syncOutput().println(reference);
      break;
    }

    bool alreadyApplied = false;
    sqlite3_stmt* existing = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT bill_reference_number, type, amount FROM web_payment_sync WHERE web_transaction_id = ? LIMIT 1;", -1, &existing, nullptr) != SQLITE_OK) {
      Serial.print(F("Web payment lookup prepare failed: "));
      Serial.println(sqlite3_errmsg(db));
      success = false;
      syncOutput().println(F("ERR|WEB_PAYMENT_LOOKUP_FAILED"));
      break;
    }
    sqlite3_bind_int64(existing, 1, webId);
    const int existingRc = sqlite3_step(existing);
    if (existingRc == SQLITE_ROW) {
      const String existingRef = reinterpret_cast<const char*>(sqlite3_column_text(existing, 0));
      const String existingType = reinterpret_cast<const char*>(sqlite3_column_text(existing, 1));
      const float existingAmount = sqlite3_column_double(existing, 2);
      alreadyApplied = existingRef == reference && existingType == type && fabsf(existingAmount - amount) < 0.005f;
      if (!alreadyApplied) success = false;
    } else if (existingRc != SQLITE_DONE) success = false;
    sqlite3_finalize(existing);
    if (!success) {
      syncOutput().println(F("ERR|WEB_PAYMENT_ID_CONFLICT"));
      break;
    }

    if (!alreadyApplied) {
      sqlite3_stmt* insert = nullptr;
      const char* insertSql =
        "INSERT INTO bill_transactions (bill_id, bill_reference_number, type, source, amount, cash_received, change, transaction_date, payment_method, processed_by_device_uid, notes, created_at, updated_at, synced, last_sync) "
        "VALUES (?, ?, ?, 'Office', ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, ?);";
      if (sqlite3_prepare_v2(db, insertSql, -1, &insert, nullptr) != SQLITE_OK) {
        success = false;
        syncOutput().println(F("ERR|WEB_PAYMENT_INSERT_FAILED"));
        break;
      }
      sqlite3_bind_int(insert, 1, billId);
      sqlite3_bind_text(insert, 2, reference.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 3, type.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_double(insert, 4, amount);
      sqlite3_bind_double(insert, 5, cashReceived);
      sqlite3_bind_double(insert, 6, changeAmount);
      sqlite3_bind_text(insert, 7, transactionDate.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 8, method.c_str(), -1, SQLITE_TRANSIENT);
      const String deviceUid = getDeviceUID();
      sqlite3_bind_text(insert, 9, deviceUid.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 10, notes.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 11, nowText.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 12, nowText.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(insert, 13, nowText.c_str(), -1, SQLITE_TRANSIENT);
      const int insertRc = sqlite3_step(insert);
      sqlite3_finalize(insert);
      if (insertRc != SQLITE_DONE) {
        success = false;
        syncOutput().println(F("ERR|WEB_PAYMENT_INSERT_FAILED"));
        break;
      }

      sqlite3_stmt* mapping = nullptr;
      if (sqlite3_prepare_v2(db, "INSERT INTO web_payment_sync (web_transaction_id, bill_transaction_id, bill_reference_number, type, amount) VALUES (?, ?, ?, ?, ?);", -1, &mapping, nullptr) != SQLITE_OK) {
        success = false;
        syncOutput().println(F("ERR|WEB_PAYMENT_MAP_FAILED"));
        break;
      }
      sqlite3_bind_int64(mapping, 1, webId);
      sqlite3_bind_int64(mapping, 2, sqlite3_last_insert_rowid(db));
      sqlite3_bind_text(mapping, 3, reference.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(mapping, 4, type.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_double(mapping, 5, amount);
      const int mappingRc = sqlite3_step(mapping);
      sqlite3_finalize(mapping);
      if (mappingRc != SQLITE_DONE) {
        success = false;
        syncOutput().println(F("ERR|WEB_PAYMENT_MAP_FAILED"));
        break;
      }
    }

    sqlite3_stmt* update = nullptr;
    const char* updateSql = hasBillAmounts
      ? "UPDATE bills SET status = ?, synced = 1, last_sync = ?, updated_at = ?, charges = ?, penalty = ?, total_due = ? WHERE bill_id = ?;"
      : "UPDATE bills SET status = ?, synced = 1, last_sync = ?, updated_at = ? WHERE bill_id = ?;";
    if (sqlite3_prepare_v2(db, updateSql, -1, &update, nullptr) != SQLITE_OK) {
      success = false;
      syncOutput().printf("ERR|WEB_PAYMENT_BILL_UPDATE_FAILED|prepare|%s\n", sqlite3_errmsg(db));
      break;
    }
    sqlite3_bind_text(update, 1, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(update, 2, nowText.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(update, 3, nowText.c_str(), -1, SQLITE_TRANSIENT);
    if (hasBillAmounts) {
      sqlite3_bind_double(update, 4, charges);
      sqlite3_bind_double(update, 5, penalty);
      sqlite3_bind_double(update, 6, totalDue);
    }
    sqlite3_bind_int(update, hasBillAmounts ? 7 : 4, billId);
    const int updateRc = sqlite3_step(update);
    const int affected = sqlite3_changes(db);
    sqlite3_finalize(update);
    if (updateRc != SQLITE_DONE || affected != 1) {
      success = false;
      syncOutput().println(F("ERR|WEB_PAYMENT_BILL_UPDATE_FAILED"));
      break;
    }

    if (!writeWebPaymentBalance(billId, amountPaid, balanceDue)) {
      success = false;
      break;
    }
  }

  if (!success) {
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    return true;
  }
  if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
    sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
    syncOutput().println(F("ERR|WEB_PAYMENT_COMMIT_FAILED"));
    return true;
  }

  syncOutput().print(F("ACK|WEB_PAYMENT_CHUNK|"));
  syncOutput().println(chunkIndex);
  return true;
}

#endif
