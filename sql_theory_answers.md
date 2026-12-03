# 1. What is SQL injection?
SQL injection is a security vulnerability that occurs when untrusted input is interpreted as part of an SQL command. An attacker could use it to access, modify or delete information without authorization.

The SQL statement defines what the database should do, while bound parameters provide the values the statement should use. Parameterized queries protect against SQL injection by keeping the SQL instructions separate from the input values, so the database treats those values as data rather than executable commands.
# 2. Explain the purpose of a primary key and a foreign key.
A primary key uniquely identifies each record in a table. It cannot contain duplicate or NULL values.

A foreign key creates a relationship between two tables by referencing a key in another table. It helps maintain referential integrity by preventing invalid relationships between records.

For example, in a payment system, transaction_id could be the primary key of a transactions table, while merchant_id could be a foreign key referencing the primary key of a merchants table.
# 3. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.
Atomicity is one of the ACID properties. It ensures that all operations within a database transaction are completed successfully or none of them are applied.

If both updates succeed, COMMIT permanently saves the changes. If the second update fails, ROLLBACK undoes the changes made during the transaction, including the first update.

For example, if money is deducted from one account but cannot be deposited into another, ROLLBACK prevents the money from being lost.
# 4. What is a lost update? Explain one database-level method of preventing it.
A lost update occurs when two clients read the same record and one client's update overwrites the changes made by the other.

One way to prevent this is through database locking. In SQLite, BEGIN IMMEDIATE acquires write access before reading and updating the record. This prevents another writer from modifying the database during that transaction. The second client must wait or retry and read the updated value before making its own changes.
# 5. Explain how an index can speed up searches and identify one cost of maintaining indexes.
An index is a database structure that helps locate records more efficiently without having to scan the entire table.

For example, a composite index on STAN, RRN and transaction date allows the database to locate a specific transaction more quickly, even when the table contains millions of records.

One disadvantage is that indexes require additional storage space and can slow down INSERT, UPDATE and DELETE operations because the database must also maintain the indexes.