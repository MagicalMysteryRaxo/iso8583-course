
#include "expiration_validation.hpp"
#include <algorithm>

namespace payment_gateway
{

    namespace
    {

        bool four_digits(const std::string &value)
        {
            return value.size() == 4 &&
                   std::all_of(value.begin(), value.end(),
                               [](unsigned char c)
                               {
                                   return c >= '0' && c <= '9';
                               });
        }

        bool is_leap_year(int year)
        {
            return year % 4 == 0 &&
                   (year % 100 != 0 || year % 400 == 0);
        }

        int days_in_month(int month, int year)
        {
            const int days[] = {
                31, 28, 31, 30, 31, 30,
                31, 31, 30, 31, 30, 31};

            if (month < 1 || month > 12)
                return 0;

            if (month == 2 && is_leap_year(year))
                return 29;

            return days[month - 1];
        }

    } // namespace

    bool expiration_rule_applies(const ParsedMessage &request)
    {
        return request.mti.size() == 4 &&
               request.mti[2] == '0' &&
               request.mti[1] != '4' &&
               request.present[14];
    }

    std::string validate_expiration(
        const ParsedMessage &request,
        int transaction_year)
    {
        if (!expiration_rule_applies(request))
            return "";

        if (!request.present[13])
            return "30";

        const auto &de13 = request.fields[13];
        const auto &de14 = request.fields[14];

        if (!four_digits(de13) || !four_digits(de14))
            return "30";

        const int transaction_month = std::stoi(de13.substr(0, 2));
        const int transaction_day = std::stoi(de13.substr(2, 2));

        const int expiration_year = 2000 + std::stoi(de14.substr(0, 2));
        const int expiration_month = std::stoi(de14.substr(2, 2));

        if (transaction_month < 1 || transaction_month > 12 ||
            transaction_day < 1 ||
            transaction_day > days_in_month(
                                  transaction_month, transaction_year))
            return "30";

        if (expiration_month < 1 || expiration_month > 12)
            return "30";

        if (transaction_year > expiration_year ||
            (transaction_year == expiration_year &&
             transaction_month > expiration_month))
            return "54";

        return "";
    }

} // namespace payment_gateway
