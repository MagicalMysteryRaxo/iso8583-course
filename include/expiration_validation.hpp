#pragma once

#include "iso8583_parser.hpp"
#include <string>

namespace payment_gateway
{

    bool expiration_rule_applies(const ParsedMessage &request);

    std::string validate_expiration(
        const ParsedMessage &request,
        int transaction_year);

} // namespace payment_gateway