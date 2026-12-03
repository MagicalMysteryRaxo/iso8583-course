#include "persistence.hpp"

#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace payment_gateway
{
    static bool is_decimal(const std::string &value)
    {
        return !value.empty() &&
               std::all_of(value.begin(), value.end(),
                           [](char ch)
                           {
                               return ch >= '0' && ch <= '9';
                           });
    }

    static std::string resolve_transaction_date(
        const std::string &mmdd)
    {
        if (mmdd.size() != 4 || !is_decimal(mmdd))
        {
            throw std::runtime_error("Invalid transaction date");
        }

        int month = std::stoi(mmdd.substr(0, 2));
        int day = std::stoi(mmdd.substr(2, 2));

        std::time_t now = std::time(nullptr);
        std::tm utc{};

        if (!gmtime_r(&now, &utc))
        {
            throw std::runtime_error("UTC conversion failed");
        }

        int current_year = utc.tm_year + 1900;

        std::time_t best_distance = 0;
        std::string best_date;

        for (int year = current_year - 1;
             year <= current_year + 1; ++year)
        {

            std::tm candidate{};
            candidate.tm_year = year - 1900;
            candidate.tm_mon = month - 1;
            candidate.tm_mday = day;

            std::time_t timestamp = timegm(&candidate);

            // Reject invalid calendar dates.
            if (candidate.tm_mon != month - 1 ||
                candidate.tm_mday != day ||
                candidate.tm_year != year - 1900)
            {
                continue;
            }

            auto distance = timestamp > now
                                ? timestamp - now
                                : now - timestamp;

            if (best_date.empty() || distance < best_distance)
            {
                best_distance = distance;

                std::ostringstream output;
                output << std::put_time(
                    &candidate, "%Y-%m-%d");

                best_date = output.str();
            }
        }

        if (best_date.empty())
        {
            throw std::runtime_error("Invalid calendar date");
        }

        return best_date;
    }

    std::optional<FinancialEvent> map_financial_event(
        const ParsedMessage &message)
    {
        FinancialEvent event;

        const auto &mti = message.mti;

        if (mti == "0100" || mti == "0110")
        {
            event.operation = "AUTHORIZATION";
        }
        else if (mti == "0200" || mti == "0210")
        {
            event.operation = "FINANCIAL";
        }
        else if (mti == "0220" || mti == "0230")
        {
            event.operation = "ADVICE";
        }
        else if (mti == "0420" || mti == "0430")
        {
            event.operation = "REVERSAL";
        }
        else
        {
            return std::nullopt;
        }

        event.is_request =
            mti == "0100" ||
            mti == "0200" ||
            mti == "0220" ||
            mti == "0420";

        // Required correlation fields.
        if (!message.present[11] ||
            !message.present[37] ||
            !message.present[13])
        {
            throw std::runtime_error(
                "Missing financial correlation fields");
        }

        event.stan = message.fields[11];
        event.rrn = message.fields[37];

        if (event.stan.size() != 6 ||
            !is_decimal(event.stan) ||
            event.rrn.size() != 12 ||
            event.rrn.find_first_not_of(' ') == std::string::npos)
        {
            throw std::runtime_error(
                "Invalid financial correlation fields");
        }

        event.transaction_date =
            resolve_transaction_date(message.fields[13]);

        // DE4: Amount in minor currency units.
        if (message.present[4])
        {
            const auto &amount = message.fields[4];

            if (amount.size() != 12 || !is_decimal(amount))
            {
                throw std::runtime_error("Invalid amount");
            }

            event.amount_minor = std::stoll(amount);
        }

        // DE42: Merchant reference.
        if (message.present[42])
        {
            std::string merchant = message.fields[42];

            while (!merchant.empty() && merchant.back() == ' ')
            {
                merchant.pop_back();
            }

            if (!merchant.empty())
            {
                event.merchant_ref = merchant;
            }
        }

        // DE49: Currency code.
        if (message.present[49])
        {
            const auto &currency = message.fields[49];

            if (currency.size() != 3 || !is_decimal(currency))
            {
                throw std::runtime_error("Invalid currency");
            }

            event.currency = currency;
        }

        // DE39: Response outcome.
        if (!event.is_request)
        {
            if (!message.present[39] ||
                message.fields[39].size() != 2)
            {
                throw std::runtime_error("Missing or invalid outcome");
            }

            event.outcome_code = message.fields[39];
        }

        return event;
    }

    static void bind_correlation(Statement &st, const FinancialEvent &event)
    {
        st.bind(":stan", event.stan);
        st.bind(":rrn", event.rrn);
        st.bind(":day", event.transaction_date);
        st.bind(":operation", event.operation);
    }

    void persist_event(Database &db, const FinancialEvent &event)
    {
        auto transaction = db.begin_transaction();

        std::optional<std::int64_t> existing_id;
        std::string existing_status;

        // Search for an existing business operation.
        {
            auto st = db.prepare(
                "SELECT id, status FROM transactions "
                "WHERE stan = :stan "
                "AND rrn = :rrn "
                "AND transaction_date = :day "
                "AND operation = :operation");

            bind_correlation(st, event);

            if (st.step())
            {
                existing_id = st.column_int64(0);
                existing_status = st.column_text(1);

                if (st.step())
                {
                    throw std::runtime_error(
                        "Ambiguous transaction correlation");
                }
            }
        }

        if (event.is_request)
        {

            // Ignore duplicate requests.
            if (existing_id.has_value())
            {
                transaction.commit();
                return;
            }

            {
                auto st = db.prepare(
                    "INSERT INTO transactions ("
                    "stan, rrn, transaction_date, "
                    "operation, cardholder_ref, "
                    "merchant_ref, amount_minor, currency, "
                    "status, outcome_code, "
                    "created_at, completed_at"
                    ") VALUES ("
                    ":stan, :rrn, :day, "
                    ":operation, NULL, "
                    ":merchant, :amount, :currency, "
                    "'PENDING', NULL, "
                    "strftime('%Y-%m-%dT%H:%M:%SZ', 'now'), "
                    "NULL)");

                bind_correlation(st, event);

                if (event.merchant_ref)
                {
                    st.bind(":merchant", *event.merchant_ref);
                }

                if (event.amount_minor)
                {
                    st.bind(":amount", *event.amount_minor);
                }

                if (event.currency)
                {
                    st.bind(":currency", *event.currency);
                }

                st.step();

                if (db.changes() != 1)
                {
                    throw std::runtime_error(
                        "Transaction insertion failed");
                }
            }
        }
        else
        {

            // A response must match an existing request.
            if (!existing_id.has_value())
            {
                throw std::runtime_error(
                    "Unmatched financial response");
            }

            // Do not overwrite completed transactions.
            if (existing_status != "PENDING")
            {
                transaction.commit();
                return;
            }

            if (!event.outcome_code.has_value())
            {
                throw std::runtime_error(
                    "Missing response outcome");
            }

            const std::string status =
                *event.outcome_code == "00"
                    ? "APPROVED"
                    : "DECLINED";

            {
                auto st = db.prepare(
                    "UPDATE transactions SET "
                    "status = :status, "
                    "outcome_code = :outcome, "
                    "completed_at = "
                    "strftime('%Y-%m-%dT%H:%M:%SZ', 'now') "
                    "WHERE id = :id "
                    "AND status = 'PENDING'");

                st.bind(":status", status);
                st.bind(":outcome", *event.outcome_code);
                st.bind(":id", *existing_id);

                st.step();

                if (db.changes() != 1)
                {
                    throw std::runtime_error(
                        "Transaction update failed");
                }
            }
        }

        transaction.commit();
    }

}