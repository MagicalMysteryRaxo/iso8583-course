
#include "expiration_validation.hpp"
#include <iostream>
#include <string>

using namespace payment_gateway;

int passed = 0;
int failed = 0;

ParsedMessage make_request(
    const std::string &mti,
    const std::string &de13,
    const std::string &de14)
{
    ParsedMessage request{};
    request.mti = mti;

    if (!de13.empty())
    {
        request.present[13] = true;
        request.fields[13] = de13;
    }

    if (!de14.empty())
    {
        request.present[14] = true;
        request.fields[14] = de14;
    }

    return request;
}

void check(
    const std::string &name,
    const ParsedMessage &request,
    int year,
    const std::string &expected)
{
    const auto actual = validate_expiration(request, year);

    if (actual == expected)
    {
        ++passed;
        std::cout << "PASS: " << name << '\n';
    }
    else
    {
        ++failed;
        std::cout << "FAIL: " << name
                  << " expected=[" << expected
                  << "] actual=[" << actual << "]\n";
    }
}

int main()
{
    // Valid and expired cards
    check("T01 Valid card",
          make_request("0200", "0615", "2612"), 2026, "");

    check("T02 Expired card",
          make_request("0200", "0615", "2605"), 2026, "54");

    // Expiration boundaries
    check("T03 Last valid day",
          make_request("0200", "0630", "2606"), 2026, "");

    check("T04 First expired day",
          make_request("0200", "0701", "2606"), 2026, "54");

    check("T05 Previous expiration year",
          make_request("0200", "0101", "2512"), 2026, "54");

    check("T06 Future expiration year",
          make_request("0200", "1231", "2701"), 2026, "");

    // Invalid expiration dates
    check("T07 Invalid expiration month",
          make_request("0200", "0615", "2613"), 2026, "30");

    check("T08 Expiration month zero",
          make_request("0200", "0615", "2600"), 2026, "30");

    check("T09 Non-numeric expiration",
          make_request("0200", "0615", "26AB"), 2026, "30");

    check("T10 Incorrect expiration length",
          make_request("0200", "0615", "261"), 2026, "30");

    // Invalid transaction dates
    check("T11 Invalid calendar date",
          make_request("0200", "0431", "2612"), 2026, "30");

    check("T12 Invalid transaction month",
          make_request("0200", "1301", "2612"), 2026, "30");

    check("T13 Invalid transaction day",
          make_request("0200", "0600", "2612"), 2026, "30");

    // Leap years
    check("T14 Invalid leap day",
          make_request("0200", "0229", "2612"), 2026, "30");

    check("T15 Valid leap day",
          make_request("0200", "0229", "2802"), 2028, "");

    // Missing and malformed fields
    check("T16 Missing DE13",
          make_request("0200", "", "2612"), 2026, "30");

    check("T17 Missing DE14",
          make_request("0200", "0615", ""), 2026, "");

    check("T18 Non-numeric DE13",
          make_request("0200", "06AB", "2612"), 2026, "30");

    check("T19 Incorrect DE13 length",
          make_request("0200", "615", "2612"), 2026, "30");

    // Applicable transaction types
    check("T20 Authorization request",
          make_request("0100", "0615", "2605"), 2026, "54");

    check("T21 Financial request",
          make_request("0200", "0615", "2605"), 2026, "54");

    check("T22 File action request",
          make_request("0300", "0615", "2605"), 2026, "54");

    check("T23 Network management request",
          make_request("0800", "0615", "2605"), 2026, "54");

    // Exempt messages
    check("T24 Reversal request",
          make_request("0400", "0615", "2605"), 2026, "");

    check("T25 Financial advice",
          make_request("0220", "0615", "2605"), 2026, "");

    check("T26 Reversal advice",
          make_request("0420", "0615", "2605"), 2026, "");

    check("T27 Authorization response",
          make_request("0110", "0615", "2605"), 2026, "");

    check("T28 Financial response",
          make_request("0210", "0615", "2605"), 2026, "");

    // Processing code independence
    auto request = make_request("0200", "0615", "2605");
    request.present[3] = true;
    request.fields[3] = "310000";

    check("T29 Different processing code",
          request, 2026, "54");

    std::cout << "\nPassed: " << passed
              << "\nFailed: " << failed << '\n';

    return failed == 0 ? 0 : 1;
}
