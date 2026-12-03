#pragma once

#include "database.hpp"
#include "iso8583_parser.hpp"

#include <string>
#include <optional>
#include <cstdint>

namespace payment_gateway {

struct FinancialEvent {
    bool is_request = false;

    std::string operation;
    std::string stan;
    std::string rrn;
    std::string transaction_date;

    std::optional<std::string> merchant_ref;
    std::optional<std::int64_t> amount_minor;
    std::optional<std::string> currency;
    std::optional<std::string> outcome_code;
};

std::optional<FinancialEvent> map_financial_event(
    const ParsedMessage& message
);

void persist_event(
    Database& db,
    const FinancialEvent& event
);

} // namespace payment_gateway
