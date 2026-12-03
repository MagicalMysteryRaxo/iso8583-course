import argparse
import sqlite3

from test_persistence import (
    request,
    reply,
    gateway_env,
    send,
    rows,
    await_rows
)


def test_duplicates(binary):
    req, fields = request()
    ans = reply("0100", fields)

    with gateway_env(binary, {req: ans}) as (p, db, auth):
        assert send(p, [req], expect=1) == [ans]

        first = await_rows(
            db,
            lambda x: len(x) == 1
            and x[0]["status"] == "APPROVED"
        )[0]

        assert send(p, [req], expect=1) == [ans]

        result = rows(db)

        assert len(result) == 1
        assert result[0] == first
        assert auth.received.count(req) == 2


def test_advice(binary):
    req, fields = request(mti="0220")
    ans = reply("0220", fields)

    with gateway_env(binary, {req: ans}) as (p, db, auth):
        assert send(p, [req], expect=1) == [ans]

        result = await_rows(
            db,
            lambda x: len(x) == 1
            and x[0]["status"] == "APPROVED"
        )

        assert result[0]["operation"] == "ADVICE"
        assert result[0]["outcome_code"] == "00"


def test_date_reuse(binary):
    req1, f1 = request(date="0101")
    req2, f2 = request(date="0102")

    ans1 = reply("0100", f1, outcome="00")
    ans2 = reply("0100", f2, outcome="05")

    with gateway_env(
        binary, {req1: ans1, req2: ans2}
    ) as (p, db, auth):

        assert send(
            p, [req1, req2], expect=2
        ) == [ans1, ans2]

        result = await_rows(
            db,
            lambda x: len(x) == 2
            and all(r["status"] != "PENDING" for r in x)
        )

        assert result[0]["stan"] == result[1]["stan"]
        assert result[0]["rrn"] == result[1]["rrn"]

        assert (
            result[0]["transaction_date"]
            != result[1]["transaction_date"]
        )

        outcomes = {
            r["transaction_date"][-5:]: r["status"]
            for r in result
        }

        assert outcomes["01-01"] == "APPROVED"
        assert outcomes["01-02"] == "DECLINED"


def test_out_of_order(binary):
    req1, f1 = request(
        stan="100001",
        rrn="123456789001"
    )

    req2, f2 = request(
        stan="100002",
        rrn="123456789002"
    )

    ans1 = reply("0100", f1, outcome="00")
    ans2 = reply("0100", f2, outcome="05")

    with gateway_env(
        binary,
        {req1: ans1, req2: ans2},
        reorder=True
    ) as (p, db, auth):

        assert send(
            p, [req1, req2], expect=2
        ) == [ans2, ans1]

        result = await_rows(
            db,
            lambda x: len(x) == 2
            and all(r["status"] != "PENDING" for r in x)
        )

        outcomes = {
            r["stan"]: r["status"] for r in result
        }

        assert outcomes["100001"] == "APPROVED"
        assert outcomes["100002"] == "DECLINED"


def test_database_failure(binary):
    req, fields = request()
    ans = reply("0100", fields)

    with gateway_env(binary, {req: ans}) as (p, db, auth):

        # Force a database failure.
        with sqlite3.connect(db) as conn:
            conn.execute("DROP TABLE transactions")
            conn.commit()

        # The gateway must still forward both messages.
        assert send(p, [req], expect=1) == [ans]
        assert req in auth.received

        # Confirm the gateway is still operational.
        assert send(p, [req], expect=1) == [ans]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--gateway", required=True)
    args = parser.parse_args()

    tests = [
        test_duplicates,
        test_advice,
        test_date_reuse,
        test_out_of_order,
        test_database_failure
    ]

    passed = 0

    for test in tests:
        try:
            test(args.gateway)
            print("PASS", test.__name__)
            passed += 1
        except Exception as error:
            print("FAIL", test.__name__, repr(error))

    print(f"ADDITIONAL: {passed}/{len(tests)} passed")

    return 0 if passed == len(tests) else 1


if __name__ == "__main__":
    raise SystemExit(main())
    