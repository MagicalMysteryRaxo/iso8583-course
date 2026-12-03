#include "database.hpp"
#include <limits>
#include <cctype>
#include <utility>

namespace payment_gateway {

Database::Database(const std::string& filename) {
    int rc = sqlite3_open_v2(
        filename.c_str(),
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr
    );

    if (rc != SQLITE_OK) {
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw DatabaseError("Failed to open database");
    }

    try {
        if (sqlite3_busy_timeout(db_, 5000) != SQLITE_OK) {
            throw DatabaseError("Failed to configure busy timeout");
        }

        execute_trusted("PRAGMA foreign_keys = ON;");
    } catch (...) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw;
    }
}

Database::~Database() noexcept {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

Statement Database::prepare(const std::string& sql) {
    sqlite3_stmt* statement = nullptr;
    const char* tail = nullptr;

    int rc = sqlite3_prepare_v2(
        db_, sql.c_str(), -1, &statement, &tail
    );

    if (rc != SQLITE_OK || !statement) {
        sqlite3_finalize(statement);
        throw DatabaseError("Failed to prepare SQL");
    }

    while (tail && *tail &&
           std::isspace(static_cast<unsigned char>(*tail))) {
        ++tail;
    }

    if (tail && *tail != '\0') {
        sqlite3_finalize(statement);
        throw DatabaseError("Multiple SQL statements are not allowed");
    }

    return Statement(statement);
}

void Database::execute_trusted(const std::string& sql) {
    char* error = nullptr;

    int rc = sqlite3_exec(
        db_,
        sql.c_str(),
        nullptr,
        nullptr,
        &error
    );

    if (rc != SQLITE_OK) {
        sqlite3_free(error);
        throw DatabaseError(
            "Trusted SQL execution failed. Code: " +
            std::to_string(rc)
        );
    }

    sqlite3_free(error);
}

Transaction Database::begin_transaction() {
    execute_trusted("BEGIN IMMEDIATE;");
    return Transaction(*this);
}

std::int64_t Database::last_insert_id() const {
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const {
    return sqlite3_changes(db_);
}

Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}

Statement::~Statement() noexcept {
    if (statement_) {
        sqlite3_finalize(statement_);
    }
}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (statement_) {
            sqlite3_finalize(statement_);
        }

        statement_ = other.statement_;
        other.statement_ = nullptr;
    }

    return *this;
}

Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) {
    other.statement_ = nullptr;
}

void Statement::bind(int index, std::int64_t value) {
    if (!statement_ || index < 1 ||
        index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Invalid parameter index");
    }

    if (sqlite3_bind_int64(statement_, index, value) != SQLITE_OK) {
        throw DatabaseError("Integer binding failed");
    }
}

void Statement::bind(int index, std::string_view value) {
    if (!statement_ || index < 1 ||
        index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Invalid parameter index");
    }

    if (value.size() >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw DatabaseError("Text value too long");
    }

    if (sqlite3_bind_text(
            statement_,
            index,
            value.empty() ? "" : value.data(),
            static_cast<int>(value.size()),
            SQLITE_TRANSIENT
        ) != SQLITE_OK) {
        throw DatabaseError("Text binding failed");
    }
}

void Statement::bind_null(int index) {
    if (!statement_ || index < 1 ||
        index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Invalid parameter index");
    }

    if (sqlite3_bind_null(statement_, index) != SQLITE_OK) {
        throw DatabaseError("NULL binding failed");
    }
}

void Statement::bind(std::string_view name, std::int64_t value) {
    if (!statement_) {
        throw DatabaseError("Invalid statement");
    }

    const std::string parameter(name);

    int index = sqlite3_bind_parameter_index(
        statement_, parameter.c_str()
    );

    if (index == 0) {
        throw DatabaseError("Unknown SQL parameter");
    }

    bind(index, value);
}

void Statement::bind(std::string_view name, std::string_view value) {
    if (!statement_) {
        throw DatabaseError("Invalid statement");
    }

    const std::string parameter(name);

    int index = sqlite3_bind_parameter_index(
        statement_, parameter.c_str()
    );

    if (index == 0) {
        throw DatabaseError("Unknown SQL parameter");
    }

    bind(index, value);
}

bool Statement::step() {
    if (!statement_) {
        throw DatabaseError("Invalid statement");
    }

    int rc = sqlite3_step(statement_);

    if (rc == SQLITE_ROW) {
        return true;
    }

    if (rc == SQLITE_DONE) {
        return false;
    }

    throw DatabaseError(
        "SQL execution failed. Code: " +
        std::to_string(rc)
    );
}

std::int64_t Statement::column_int64(int column) const {
    if (!statement_ || column < 0 ||
        column >= sqlite3_data_count(statement_)) {
        throw DatabaseError("Invalid result column");
    }

    return sqlite3_column_int64(statement_, column);
}

std::string Statement::column_text(int column) const {
    if (!statement_ || column < 0 ||
        column >= sqlite3_data_count(statement_)) {
        throw DatabaseError("Invalid result column");
    }

    const auto* text = sqlite3_column_text(statement_, column);

    if (!text) {
        return {};
    }

    return std::string(
        reinterpret_cast<const char*>(text),
        static_cast<std::size_t>(
            sqlite3_column_bytes(statement_, column)
        )
    );
}

bool Statement::column_is_null(int column) const {
    if (!statement_ || column < 0 ||
        column >= sqlite3_data_count(statement_)) {
        throw DatabaseError("Invalid result column");
    }

    return sqlite3_column_type(statement_, column) == SQLITE_NULL;
}

void Statement::reset() {
    if (!statement_) {
        throw DatabaseError("Invalid statement");
    }

    int reset_rc = sqlite3_reset(statement_);
    int clear_rc = sqlite3_clear_bindings(statement_);

    if (reset_rc != SQLITE_OK || clear_rc != SQLITE_OK) {
        throw DatabaseError("Failed to reset statement");
    }
}

Transaction::Transaction(Database& database) : database_(&database), active_(true) {}
Transaction::~Transaction() noexcept {
    if (active_ && database_) {
        try {
            rollback();
        } catch (...) {
            // Destructors must not throw.
        }
    }
}

Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr; other.active_ = false;
}

Transaction& Transaction::operator=(Transaction&& other) noexcept {
    if (this != &other) {
        if (active_ && database_) {
            try {
                rollback();
            } catch (...) {
                // Do not abandon ownership of an active transaction.
                return *this;
            }
        }

        database_ = other.database_;
        active_ = other.active_;

        other.database_ = nullptr;
        other.active_ = false;
    }

    return *this;
}

void Transaction::commit() {
    if (!active_ || !database_) {
        throw DatabaseError("No active transaction");
    }

    database_->execute_trusted("COMMIT;");
    active_ = false;
}

void Transaction::rollback() {
    if (!active_ || !database_) {
        return;
    }

    database_->execute_trusted("ROLLBACK;");
    active_ = false;
}

} // namespace payment_gateway
