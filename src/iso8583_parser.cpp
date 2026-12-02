#include "iso8583_parser.hpp"

#include <utility>

namespace payment_gateway {

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};

    table[2]   = {FieldFormat::llvar, 19};
    table[3]   = {FieldFormat::fixed, 6};
    table[4]   = {FieldFormat::fixed, 12};
    table[7]   = {FieldFormat::fixed, 10};
    table[11]  = {FieldFormat::fixed, 6};
    table[12]  = {FieldFormat::fixed, 6};
    table[13]  = {FieldFormat::fixed, 4};
    table[14]  = {FieldFormat::fixed, 4};
    table[18]  = {FieldFormat::fixed, 4};
    table[22]  = {FieldFormat::fixed, 3};
    table[25]  = {FieldFormat::fixed, 2};
    table[32]  = {FieldFormat::llvar, 11};
    table[35]  = {FieldFormat::llvar, 37};
    table[37]  = {FieldFormat::fixed, 12};
    table[39]  = {FieldFormat::fixed, 2};
    table[41]  = {FieldFormat::fixed, 8};
    table[42]  = {FieldFormat::fixed, 15};
    table[49]  = {FieldFormat::fixed, 3};
    table[55]  = {FieldFormat::lllvar, 510};
    table[123] = {FieldFormat::lllvar, 15};

    return table;
}

std::string Iso8583Parser::parse_fixed(
    const std::string& wire,
    std::size_t& offset,
    std::size_t length) {

    if (offset > wire.size() ||
        length > wire.size() - offset) {
        throw ParseError("Invalid FIXED field length");
    }

    std::string value = wire.substr(offset, length);

    offset += length;

    return value;
}

std::string Iso8583Parser::parse_llvar(
    const std::string& wire,
    std::size_t& offset,
    std::size_t maximum) {

    std::string prefix = parse_fixed(wire, offset, 2);

    std::size_t length = 0;

    for (char c : prefix) {
        if (c < '0' || c > '9') {
            throw ParseError("Invalid LLVAR prefix");
        }

        length = length * 10 + (c - '0');
    }

    if (length > maximum) {
        throw ParseError("LLVAR exceeds maximum length");
    }

    return parse_fixed(wire, offset, length);
}

std::string Iso8583Parser::parse_lllvar(
    const std::string& wire,
    std::size_t& offset,
    std::size_t maximum) {

    std::string prefix = parse_fixed(wire, offset, 3);

    std::size_t length = 0;

    for (char c : prefix) {
        if (c < '0' || c > '9') {
            throw ParseError("Invalid LLLVAR prefix");
        }

        length = length * 10 + (c - '0');
    }

    if (length > maximum) {
        throw ParseError("LLLVAR exceeds maximum length");
    }

    return parse_fixed(wire, offset, length);
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire,
    std::size_t& offset) {

    PresenceMap present{};

    auto decode_bitmap = [&](std::size_t first_de) {

        std::string bitmap = parse_fixed(wire, offset, 16);

        for (std::size_t i = 0; i < bitmap.size(); ++i) {

            char c = bitmap[i];
            int value = 0;

            if (c >= '0' && c <= '9') {
                value = c - '0';
            } else if (c >= 'A' && c <= 'F') {
                value = c - 'A' + 10;
            } else if (c >= 'a' && c <= 'f') {
                value = c - 'a' + 10;
            } else {
                throw ParseError("Invalid bitmap character");
            }

            for (std::size_t bit = 0; bit < 4; ++bit) {

                std::size_t de = first_de + i * 4 + bit;

                present[de] = (value & (8 >> bit)) != 0;
            }
        }
    };

    decode_bitmap(1);

    if (present[1]) {
        decode_bitmap(65);
    }

    present[1] = false;

    return present;
}

ParsedMessage Iso8583Parser::parse(
    const std::string& payload) const {

    ParsedMessage message{};
    std::size_t offset = 0;

    // Extract the MTI.
    message.mti = parse_fixed(payload, offset, 4);

    // Validate the MTI.
    for (char c : message.mti) {
        if (c < '0' || c > '9') {
            throw ParseError("Invalid MTI");
        }
    }

    // Decode the bitmap(s).
    message.present = parse_bitmaps(payload, offset);

    // Read each present Data Element.
    for (std::size_t de = 2; de <= 128; ++de) {

        if (!message.present[de]) {
            continue;
        }

        const FieldSpec& spec = fields_[de];

        switch (spec.format) {

            case FieldFormat::fixed:
                message.fields[de] =
                    parse_fixed(payload, offset, spec.maximum);
                break;

            case FieldFormat::llvar:
                message.fields[de] =
                    parse_llvar(payload, offset, spec.maximum);
                break;

            case FieldFormat::lllvar:
                message.fields[de] =
                    parse_lllvar(payload, offset, spec.maximum);
                break;

            case FieldFormat::unused:
            default:
                throw ParseError(
                    "Unsupported DE " + std::to_string(de));
        }
    }

    // Reject extra bytes.
    if (offset != payload.size()) {
        throw ParseError("Unexpected trailing bytes");
    }

    return message;
}

} // namespace payment_gateway
