#include "policy.hpp"
#include <cstdint>

namespace payment_gateway
{

    PolicyResult check_amount(const std::string &amount)
    {

        if (amount.size() != 12 ||
            amount.find_first_not_of("0123456789") != std::string::npos)
        {
            return {false, "30", "Invalid amount format"};
        }

        const std::int64_t amount_minor = std::stoll(amount);

        if (amount_minor >= 1000000)
        {
            return {false, "61", "Amount limit exceeded"};
        }

        return {true, "", "Amount check passed"};
    }

    PolicyResult check_pan(const std::string &pan)
    {

        if (pan.size() < 13 || pan.size() > 19 ||
            pan.find_first_not_of("0123456789") != std::string::npos)
        {
            return {false, "14", "Invalid PAN format"};
        }

        int sum = 0;
        bool double_digit = false;

        for (auto it = pan.rbegin(); it != pan.rend(); ++it)
        {

            int digit = *it - '0';

            if (double_digit)
            {
                digit *= 2;

                if (digit > 9)
                {
                    digit -= 9;
                }
            }

            sum += digit;
            double_digit = !double_digit;
        }

        if (sum % 10 != 0)
        {
            return {false, "14", "Luhn check failed"};
        }

        return {true, "", "PAN check passed"};
    }

    PolicyResult check_merchant(const std::string &merchant, Database &database)
    {
        if (merchant.size() != 15)
        {
            return {false, "30", "Invalid merchant format"};
        }

        auto statement = database.prepare(
            "SELECT 1 FROM authorized_merchants "
            "WHERE merchant_ref = :merchant LIMIT 1");

        statement.bind(":merchant", std::string_view(merchant));

        if (!statement.step())
        {
            return {false, "03", "Merchant not registered"};
        }

        return {true, "", "Merchant check passed"};
    }

    PolicyResult evaluate_policy(
        const ParsedMessage &message,
        Database *database)
    {
        // Only apply policies to authorization and financial requests.
        if (message.mti != "0100" && message.mti != "0200")
        {
            return {true, "", "Policy not applicable"};
        }

        // Check that all required policy fields are present.
        if (!message.present[4] ||
            !message.present[2] ||
            !message.present[42])
        {
            return {false, "30", "Missing required policy field"};
        }

        // Rule 1: Amount.
        auto result = check_amount(message.fields[4]);

        if (!result.allowed)
        {
            return result;
        }

        // Rule 2: PAN.
        result = check_pan(message.fields[2]);

        if (!result.allowed)
        {
            return result;
        }

        // Rule 3: Merchant.
        if (database == nullptr)
        {
            throw DatabaseError("Merchant database unavailable");
        }

        result = check_merchant(message.fields[42], *database);

        if (!result.allowed)
        {
            return result;
        }

        return {true, "", "All policy checks passed"};
    }
}