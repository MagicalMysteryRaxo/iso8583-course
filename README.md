# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.



#
## 1. FIXED field bounds checking
substr() can return fewer bytes than requested without throwing an error. This could cause the parser to accept an incomplete field. To prevent this, check that the offset is valid and that at least six bytes remain.

```sh
if (offset > wire.size() || 6 > wire.size() - offset) {
    throw ParseError("Invalid field length");
}
```


## 2. Integer overflow
Since std::size_t is unsigned, adding two large values can cause the result to wrap around to a smaller number, making the bounds check unreliable. Using subtraction avoids this problem.

```sh
if (offset > wire.size() || length > wire.size() - offset) {
    throw ParseError("Invalid field length");
}
```

## 3. Buffer overflow
Copying 24 bytes into a 16-byte buffer writes eight bytes outside its boundaries. This can corrupt nearby memory, crash the program or allow an attacker to manipulate its execution and run unauthorized code.

One defense is to check the incoming length against the buffer's capacity before copying.

## 4. Unsafe memory copying
memcpy() does not automatically check the vector's size. If declared_length exceeds 32 bytes, it can cause a buffer overflow.

Before copying, the parser must check that the declared length does not exceed the specification's maximum, the destination's capacity or the available source bytes. The source pointer must also be valid.

## 5. Format-string injection
printf(received_text) interprets incoming text as formatting instructions. An attacker could exploit this to read or modify memory.

Using printf("%s", received_text) treats the incoming text as data instead. Additional precautions include checking null termination, limiting the string's length, sanitizing control characters and avoiding logging sensitive card information.
