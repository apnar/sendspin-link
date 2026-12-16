// sendspin-link: text helpers shared by the parsers and the JSON the settings page reads
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <type_traits>
#include <vector>

namespace sl {

std::string lower(std::string s);                    // ASCII only
std::string upper(std::string s);
std::string trim(const std::string& s);              // spaces, tabs, line ends at both ends
// Valid UTF-8 of at most max bytes: control characters dropped, a broken sequence replaced by U+FFFD, cut only
// between characters (a name from a radio, for the page's JSON and Home Assistant's strings)
std::string clean_utf8(const std::string& s, size_t max);

int hex_digit(char c);                               // 0..15, -1 for none
std::string hex_encode(const std::string& bytes);    // lower-case
bool hex_decode(const std::string& hex, std::string* out);

std::string b64_encode(const std::string& bytes);    // standard alphabet, padded
// Strict: the standard alphabet, then only the padding a whole group needs and line ends; anything else, or a
// length no encoder makes, is a failure
bool b64_decode(const std::string& in, std::string* out);

std::string json_str(const std::string& s);          // a JSON string literal, quoted and escaped

// Numbers from text, the whole of it (no trailing junk; leading and trailing spaces are allowed)
bool parse_long(const std::string& s, long* out, int base = 10);
long to_long(const std::string& s, long dflt);
double to_double(const std::string& s, double dflt);
// Whitespace-separated words
std::vector<std::string> words(const std::string& s);

// A JSON object, member by member: Json().add("a", 1).add("b", "x").str() == {"a":1,"b":"x"}
class Json {
public:
    Json& add(const char* k, const std::string& v) { return raw(k, json_str(v)); }
    Json& add(const char* k, const char* v) { return raw(k, json_str(v)); }
    Json& add(const char* k, bool v) { return raw(k, v ? "true" : "false"); }
    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
    Json& add(const char* k, T v) { return raw(k, std::to_string(v)); }
    Json& add(const char* k, double v) = delete;   // a number with decimals: say how many
    Json& add(const char* k, double v, int decimals) {
        char b[48];
        std::snprintf(b, sizeof b, "%.*f", decimals, v);
        return raw(k, b);
    }
    Json& raw(const char* k, const std::string& json) {   // a value that is JSON already (an object, null)
        s_ += s_.size() > 1 ? "," : "";
        s_ += json_str(k) + ":" + json;
        return *this;
    }
    std::string str() const { return s_ + "}"; }

private:
    std::string s_ = "{";
};

// The settings page's answers: {"ok":..} and {"ok":false,"errors":".."}
inline std::string json_ok(bool ok) { return Json().add("ok", ok).str(); }
inline std::string json_fail(const std::string& errors) { return Json().add("ok", false).add("errors", errors).str(); }

}  // namespace sl
