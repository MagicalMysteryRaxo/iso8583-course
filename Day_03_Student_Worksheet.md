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
