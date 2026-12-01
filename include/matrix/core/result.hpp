#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace Matrix {

enum class ErrorCode : std::uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    InvalidState = 2,
    PlatformFailure = 3,
    WindowCreationFailed = 4,
    IoFailure = 5,
    NotSupported = 6,
    InternalError = 7
};

struct Error {
    ErrorCode code = ErrorCode::Ok;
    std::string message;

    [[nodiscard]] bool ok() const noexcept { return code == ErrorCode::Ok; }
};

template <typename T>
class Result {
public:
    static Result ok(T value) { return Result(std::move(value)); }
    static Result err(ErrorCode code, std::string message) {
        return Result(Error{code, std::move(message)});
    }
    static Result err(Error error) { return Result(std::move(error)); }

    [[nodiscard]] bool isOk() const noexcept { return std::holds_alternative<T>(storage_); }
    [[nodiscard]] bool isErr() const noexcept { return std::holds_alternative<Error>(storage_); }
    explicit operator bool() const noexcept { return isOk(); }

    [[nodiscard]] const T& value() const& { return std::get<T>(storage_); }
    [[nodiscard]] T& value() & { return std::get<T>(storage_); }
    [[nodiscard]] T&& value() && { return std::get<T>(std::move(storage_)); }

    [[nodiscard]] const Error& error() const& { return std::get<Error>(storage_); }

private:
    explicit Result(T value) : storage_(std::move(value)) {}
    explicit Result(Error error) : storage_(std::move(error)) {}

    std::variant<T, Error> storage_;
};

template <>
class Result<void> {
public:
    static Result ok() { return Result(Error{ErrorCode::Ok, {}}); }
    static Result err(ErrorCode code, std::string message) {
        return Result(Error{code, std::move(message)});
    }
    static Result err(Error error) { return Result(std::move(error)); }

    [[nodiscard]] bool isOk() const noexcept { return error_.ok(); }
    [[nodiscard]] bool isErr() const noexcept { return !error_.ok(); }
    explicit operator bool() const noexcept { return isOk(); }

    [[nodiscard]] const Error& error() const noexcept { return error_; }

private:
    explicit Result(Error error) : error_(std::move(error)) {}
    Error error_;
};

} // namespace Matrix
