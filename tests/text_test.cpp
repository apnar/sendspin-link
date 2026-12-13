// The text helpers (src/util/text.cpp): base64 (strict: what the ESPHome key file and HTTP Basic auth carry), hex,
// number parsing, JSON strings and objects
#include <cstdio>
#include <string>
#include <vector>

#include "util/text.h"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main() {
    std::string o;
    for (const std::string& s : std::vector<std::string>{"", "f", "fo", "foo", "foob", "fooba", "foobar", std::string("\0\xff\x10", 3)}) {
        std::string e = sl::b64_encode(s), d;
        if (!sl::b64_decode(e, &d) || d != s) { check(false, "base64 round trip"); break; }
    }
    check(sl::b64_encode("foobar") == "Zm9vYmFy" && sl::b64_encode("fo") == "Zm8=", "base64 (RFC 4648 vectors)");
    check(sl::b64_decode("Zm8=\n", &o) && o == "fo", "base64: padding and a line end");
    check(sl::b64_decode("Zm8", &o) && o == "fo", "base64: unpadded");
    check(!sl::b64_decode("Zm8=junk", &o), "base64: junk after the padding refused");
    check(!sl::b64_decode("Z", &o), "base64: a length no encoder makes refused");
    check(!sl::b64_decode("Zm9v====", &o) && !sl::b64_decode("Zm8==", &o), "base64: wrong padding refused");
    check(!sl::b64_decode("Zm 8=", &o), "base64: a space inside refused");
    check(sl::hex_decode("00ff1A", &o) && o == std::string("\0\xff\x1a", 3) && sl::hex_encode(o) == "00ff1a", "hex");
    check(!sl::hex_decode("0g", &o) && !sl::hex_decode("abc", &o), "hex: bad digits and odd lengths refused");
    long v = 0;
    check(sl::parse_long(" 42 ", &v) && v == 42 && sl::parse_long("-7", &v) && v == -7, "parse_long");
    check(!sl::parse_long("4x", &v) && !sl::parse_long("", &v) && !sl::parse_long("99999999999999999999", &v),
          "parse_long: junk, nothing and overflow refused");
    check(sl::to_long("abc", 5) == 5 && sl::to_double("1.5", 0) == 1.5 && sl::to_double("x", 2) == 2, "to_long, to_double");
    check(sl::json_str("a\"b\\\n\x01") == "\"a\\\"b\\\\\\n\\u0001\"", "JSON strings escaped");
    check(sl::Json().add("a", 1).add("b", "x").add("c", true).add("d", 1.25, 1).raw("e", "[]").str() ==
              "{\"a\":1,\"b\":\"x\",\"c\":true,\"d\":1.2,\"e\":[]}",
          "a JSON object");
    check(sl::words(" a  b\tc\n") == std::vector<std::string>{"a", "b", "c"} && sl::trim(" \tx \n") == "x", "words, trim");
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
