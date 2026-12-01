// check.h - tiny assertion counter shared by the independent C++ tests.
//
// CHECK(cond) / CHECK_EQ(actual, expected) count every check, print the first
// failures with file:line and the current SECTION, and chk::report() returns the
// process exit code (0 = all passed).
#pragma once
#include <cstdio>
#include <cstdint>
#include <string>
#include <type_traits>

namespace chk {

inline long &checks() { static long n = 0; return n; }
inline long &fails() { static long n = 0; return n; }
inline std::string &section() { static std::string s; return s; }
inline long &printed() { static long n = 0; return n; }
static const long kMaxPrinted = 40;

template <typename T>
typename std::enable_if<std::is_integral<T>::value && std::is_signed<T>::value, std::string>::type
show(const T &v) { return std::to_string((long long)v); }

template <typename T>
typename std::enable_if<std::is_integral<T>::value && !std::is_signed<T>::value, std::string>::type
show(const T &v) { return std::to_string((unsigned long long)v); }

template <typename T>
typename std::enable_if<std::is_enum<T>::value, std::string>::type
show(const T &v) { return std::to_string((long long)v); }

template <typename T>
typename std::enable_if<std::is_floating_point<T>::value, std::string>::type
show(const T &v) { char b[64]; std::snprintf(b, sizeof b, "%.9g", (double)v); return b; }

inline std::string show(bool v) { return v ? "true" : "false"; }
inline std::string show(const std::string &s) { return "\"" + s + "\""; }
inline std::string show(const char *s) { return s ? "\"" + std::string(s) + "\"" : "NULL"; }
inline std::string show(char *s) { return show((const char *)s); }

inline void fail_msg(const char *file, int line, const std::string &msg)
{
    fails()++;
    if (printed() < kMaxPrinted) {
        std::printf("FAIL [%s] %s:%d: %s\n", section().c_str(), file, line, msg.c_str());
    } else if (printed() == kMaxPrinted) {
        std::printf("... (further failures not printed)\n");
    }
    printed()++;
}

inline void note(const std::string &msg) { std::printf("NOTE [%s] %s\n", section().c_str(), msg.c_str()); }

inline int report(const char *suite)
{
    std::printf("%s: %ld checks, %ld failures\n", suite, checks(), fails());
    return fails() == 0 ? 0 : 1;
}

}  // namespace chk

#define SECTION(name) (chk::section() = (name))

#define CHECK(cond) do { chk::checks()++; if (!(cond)) chk::fail_msg(__FILE__, __LINE__, #cond); } while (0)

#define CHECK_MSG(cond, ctx) do { chk::checks()++; if (!(cond)) chk::fail_msg(__FILE__, __LINE__, std::string(#cond) + "  [" + (ctx) + "]"); } while (0)

#define CHECK_EQ(actual, expected) do { chk::checks()++; auto _a = (actual); auto _e = (expected); \
    if (!(_a == _e)) chk::fail_msg(__FILE__, __LINE__, std::string(#actual) + " == " + #expected + \
        "  (actual " + chk::show(_a) + ", expected " + chk::show(_e) + ")"); } while (0)

#define CHECK_EQ_MSG(actual, expected, ctx) do { chk::checks()++; auto _a = (actual); auto _e = (expected); \
    if (!(_a == _e)) chk::fail_msg(__FILE__, __LINE__, std::string(#actual) + " == " + #expected + \
        "  (actual " + chk::show(_a) + ", expected " + chk::show(_e) + ")  [" + (ctx) + "]"); } while (0)
