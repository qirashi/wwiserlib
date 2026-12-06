#pragma once

#include <stdexcept>
#include <string>

namespace wwiser {

// Base class for all library errors. Thrown directly for malformed data that
// makes the bank unreadable (the bank is rejected).
class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Read past the end of data or similar I/O failure. Rejects the bank.
class ReaderError final : public Error {
public:
    using Error::Error;
};

// Data inside an object doesn't match the expected layout. The parser records
// it as an error node and continues with the next object.
class ParseError final : public Error {
public:
    using Error::Error;
};

// The file is not a supported bank. Rejects the bank.
class VersionError : public Error {
public:
    using Error::Error;
};

// An encrypted header needs a key that can be used to read it.
class XorpadError final : public VersionError {
public:
    using VersionError::VersionError;
};

}  // namespace wwiser
