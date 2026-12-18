// sendspin-link: ssh_keys (the page's SSH keys): what goes in, what is refused, listing, adding, removing
#include "ssh_keys.h"

#include <cstdio>
#include <string>

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}

std::string b64(const std::string& in) {
    static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                     static_cast<unsigned char>(in[i + 2]);
        out += A[v >> 18]; out += A[(v >> 12) & 63]; out += A[(v >> 6) & 63]; out += A[v & 63];
    }
    if (in.size() - i == 1) {
        unsigned v = static_cast<unsigned char>(in[i]) << 16;
        out += A[v >> 18]; out += A[(v >> 12) & 63]; out += "==";
    } else if (in.size() - i == 2) {
        unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
        out += A[v >> 18]; out += A[(v >> 12) & 63]; out += A[(v >> 6) & 63]; out += "=";
    }
    return out;
}

// A public key as ssh-keygen writes it: TYPE, then base64 of [length][TYPE][key bytes]
std::string key(const std::string& type, char fill, const std::string& comment = "") {
    std::string raw;
    raw += static_cast<char>(0); raw += static_cast<char>(0); raw += static_cast<char>(0);
    raw += static_cast<char>(type.size());
    raw += type + std::string(4, '\0') + std::string(32, fill);
    return type + " " + b64(raw) + (comment.empty() ? "" : " " + comment);
}

}  // namespace

int main() {
    using namespace sl::ssh;
    Key k;
    const std::string ed = key("ssh-ed25519", 'a', "owner@laptop");
    check(parse(ed, &k).empty() && k.type == "ssh-ed25519" && k.comment == "owner@laptop", "an ed25519 key");
    check(parse("  " + key("ssh-rsa", 'b') + "\r\n", &k).empty() && k.comment.empty(), "an RSA key, no comment, spaces around");
    check(parse(key("ecdsa-sha2-nistp256", 'c', "a b c"), &k).empty() && k.comment == "a b c", "an ECDSA key, a comment with spaces");
    check(!parse("", &k).empty(), "nothing refused");
    check(!parse("command=\"/bin/sh\" " + ed, &k).empty(), "options refused");
    check(!parse("ssh-dss AAAAB3NzaC1kc3M= x", &k).empty(), "an unknown type refused");
    check(!parse("ssh-ed25519 not*base64 x", &k).empty(), "bad base64 refused");
    check(!parse("ssh-ed25519 " + key("ssh-rsa", 'd').substr(8), &k).empty(), "a key that names another type refused");
    check(!parse(ed + "\n" + ed, &k).empty(), "two lines refused");
    check(!parse(key("ssh-ed25519", 'e', "bad\x01comment"), &k).empty(), "a control character in the comment refused");
    check(!parse(key("ssh-ed25519", 'f', std::string(101, 'x')), &k).empty(), "a long comment refused");
    check(!parse("ssh-ed25519 " + std::string(2052, 'A'), &k).empty(), "a long key refused");

    std::string t, t2;
    check(add("", ed, &t).empty() && t == ed + "\n", "add to an empty file");
    check(add(t, ed, &t2) == "that key is in already", "a duplicate refused");
    check(add("# written by hand\nno-pty " + ed + "\n", key("ssh-rsa", 'g', "r"), &t2).empty() &&
              lines(t2).size() == 2, "added beside a hand-written line and a comment");
    std::string many;
    for (int i = 0; i < 16; i++) {
        std::string n;
        add(many, key("ssh-ed25519", static_cast<char>('A' + i)), &n);
        many = n;
    }
    check(lines(many).size() == 16 && !add(many, key("ssh-ed25519", 'z'), &t2).empty(), "16 keys at most");
    std::string three;
    add("", key("ssh-ed25519", '1', "one"), &three);
    add(three, key("ssh-ed25519", '2', "two"), &three);
    add(three, key("ssh-ed25519", '3', "three"), &three);
    three = "# kept\n" + three;
    const std::string two = id_of(lines(three)[1]);
    check(!remove(three, 1, id_of(lines(three)[0]), &t2).empty(), "remove: another key at that place refused");
    check(remove(three, 1, two, &t2).empty() && lines(t2).size() == 2 && t2.find("two") == std::string::npos &&
              t2.find("# kept") != std::string::npos, "remove the second key, the comment line kept");
    check(!remove(three, 3, two, &t2).empty(), "remove a key that is not there refused");
    check(remove("no-pty " + ed + "\n", 0, "no-pty " + ed, &t2).empty() && t2.empty(), "remove a hand-written line by its text");
    std::string j = list_json("no-pty " + ed + "\n" + key("ssh-rsa", 'h', "laptop") + "\n");
    check(j.find("\"id\":") != std::string::npos && j.find("\"type\":\"other\"") != std::string::npos && j.find("\"comment\":\"laptop\"") != std::string::npos &&
              j.find("\"index\":1") != std::string::npos, "list: a hand-written line as other, a key with its comment");
    check(list_json("") == "[]", "list: none");

    std::printf("\n%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
