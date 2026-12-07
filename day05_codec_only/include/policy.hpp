#pragma once

#include <string>
#include "database.hpp"
#include "iso8583_parser.hpp"

namespace payment_gateway
{

    struct PolicyResult
    {
        bool allowed;
        std::string response_code;
        std::string reason;
    };

    PolicyResult check_amount(const std::string &amount);
    PolicyResult check_pan(const std::string &pan);
    PolicyResult check_merchant(const std::string &merchant, Database &database);
    PolicyResult evaluate_policy(const ParsedMessage &message, Database *database);

}