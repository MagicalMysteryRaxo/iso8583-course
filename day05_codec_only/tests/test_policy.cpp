#include "policy.hpp"
#include <cassert>
#include <iostream>

using namespace payment_gateway;

int main()
{

    // 1. Amount validation
    assert(check_amount("000000005000").allowed);
    assert(check_amount("000000999999").allowed);
    assert(check_amount("000001000000").response_code == "61");
    assert(check_amount("000001500000").response_code == "61");
    assert(check_amount("").response_code == "30");

    std::cout << "Amount tests passed\n";

    // 2. PAN validation
    assert(check_pan("4111111111111111").allowed);
    assert(check_pan("4111111111111112").response_code == "14");
    assert(check_pan("123").response_code == "14");
    assert(check_pan("411111111111111A").response_code == "14");

    std::cout << "PAN tests passed\n";

    // 3. Merchant validation
    Database database(":memory:");

    database.execute_trusted(
        "CREATE TABLE authorized_merchants "
        "(merchant_ref TEXT PRIMARY KEY)");

    database.execute_trusted(
        "INSERT INTO authorized_merchants "
        "VALUES ('MERCHANT0000001')");

    assert(check_merchant("MERCHANT0000001", database).allowed);

    assert(check_merchant("MERCHANT0000099", database)
               .response_code == "03");

    std::cout << "Merchant tests passed\n";

    // 4. Ordered policy evaluation
    ParsedMessage message{};
    message.mti = "0200";

    message.present[2] = true;
    message.present[4] = true;
    message.present[42] = true;

    message.fields[2] = "4111111111111112";
    message.fields[4] = "000001000000";
    message.fields[42] = "MERCHANT0000099";

    assert(evaluate_policy(message, &database)
               .response_code == "61");

    message.fields[4] = "000000005000";

    assert(evaluate_policy(message, &database)
               .response_code == "14");

    message.fields[2] = "4111111111111111";

    assert(evaluate_policy(message, &database)
               .response_code == "03");

    message.fields[42] = "MERCHANT0000001";

    assert(evaluate_policy(message, &database).allowed);

    std::cout << "Policy order tests passed\n";

    // 5. Missing required field
    message.present[2] = false;

    assert(evaluate_policy(message, &database)
               .response_code == "30");

    std::cout << "Missing field test passed\n";

    // 6. Database unavailable
    message.present[2] = true;

    bool technical_failure = false;

    try
    {
        evaluate_policy(message, nullptr);
    }
    catch (const DatabaseError &)
    {
        technical_failure = true;
    }

    assert(technical_failure);

    std::cout << "Database failure test passed\n";
    std::cout << "All policy tests passed!\n";

    return 0;
}