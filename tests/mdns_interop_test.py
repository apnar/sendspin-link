"""The mDNS responder's replies read by python-zeroconf (the library Home Assistant and Music Assistant use to
browse): the queries are built by zeroconf, the replies parsed by it, so the wire format is checked against a real
implementation, not against our own parser.  No socket: tests/mdns_tool feeds the responder.

  pip install zeroconf
  python3 tests/mdns_interop_test.py build-test/tests/mdns_tool
"""
import subprocess, sys

from zeroconf import DNSIncoming, DNSOutgoing, DNSQuestion, const

TOOL = sys.argv[1]
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def start(*args):
    global p
    p = subprocess.Popen([TOOL, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)


start()


def ask(name, qtype, mdns_port=True, unicast=False, qid=0):
    out = DNSOutgoing(const._FLAGS_QR_QUERY, multicast=mdns_port, id_=qid)
    q = DNSQuestion(name, qtype, const._CLASS_IN)
    q.unicast = unicast
    out.add_question(q)
    p.stdin.write("%d %s\n" % (1 if mdns_port else 0, out.packets()[0].hex()))
    p.stdin.flush()
    uni, hx = p.stdout.readline().split()
    if hx == "-":
        return None, None
    return uni == "1", DNSIncoming(bytes.fromhex(hx))


def recs(msg):
    return list(msg.answers())


SVC = "_sendspin._tcp.local."
INST = "Echo Link." + SVC
HOST = "echo-link.local."

# browsing: PTR with SRV, TXT and A beside it
uni, m = ask(SVC, const._TYPE_PTR)
check(m is not None and m.valid and not m.is_query(), "PTR: a valid response")
rs = recs(m)
ptr = [r for r in rs if r.type == const._TYPE_PTR]
srv = [r for r in rs if r.type == const._TYPE_SRV]
txt = [r for r in rs if r.type == const._TYPE_TXT]
a = [r for r in rs if r.type == const._TYPE_A]
check(len(ptr) == 1 and ptr[0].alias == INST, "PTR names the instance")
check(len(srv) == 1 and srv[0].port == 8928 and srv[0].server == HOST, "SRV: port 8928 on echo-link.local")
check(len(txt) == 1 and b"path=/sendspin" in txt[0].text, "TXT carries the path")
check(len(a) == 1 and a[0].address == bytes([127, 0, 0, 1]), "A: the address")
check(not ptr[0].unique and srv[0].unique and a[0].unique, "cache-flush on the unique records only (not the PTR)")
check(not uni, "a multicast question: a multicast answer")

# QU: unicast back
uni, m = ask(SVC, const._TYPE_PTR, unicast=True)
check(m is not None and uni, "QU: answered unicast")

# a host lookup: A, and NSEC saying there is no AAAA
uni, m = ask(HOST, const._TYPE_A)
rs = recs(m)
check(any(r.type == const._TYPE_A for r in rs), "A lookup: answered")
nsec = [r for r in rs if r.type == const._TYPE_NSEC]
check(len(nsec) == 1 and const._TYPE_A in nsec[0].rdtypes and const._TYPE_AAAA not in nsec[0].rdtypes,
      "NSEC beside the A: A only, no AAAA")
uni, m = ask(HOST, const._TYPE_AAAA)
rs = recs(m) if m else []
check(m is not None and any(r.type == const._TYPE_NSEC for r in rs) and not any(r.type == const._TYPE_AAAA for r in rs),
      "AAAA lookup: an NSEC, no AAAA")

# ANY for the instance: SRV and TXT
uni, m = ask(INST, const._TYPE_ANY)
types = {r.type for r in recs(m)}
check(const._TYPE_SRV in types and const._TYPE_TXT in types, "ANY: SRV and TXT")

# a legacy resolver (not port 5353): its id and question back, plain class IN, a short TTL
uni, m = ask(HOST, const._TYPE_A, mdns_port=False, qid=0xBEEF)
check(m is not None and uni and m.id == 0xBEEF, "legacy: unicast, its id")
check(len(m.questions) == 1 and m.questions[0].name == HOST, "legacy: its question back")
rs = recs(m)
check(rs and all(not r.unique and r.class_ == const._CLASS_IN for r in rs), "legacy: class IN, no cache-flush bit")
check(rs and all(r.ttl <= 10 for r in rs), "legacy: TTL 10 s at most")

# someone else's name: silence
uni, m = ask("other-host.local.", const._TYPE_A)
check(m is None, "someone else's name: no answer")

p.stdin.close()
p.wait(timeout=5)

# with an IPv6 address (a documentation prefix): AAAA beside the A everywhere, and NSEC naming both
V6 = bytes.fromhex("20010db8000000000000000000000001")
start(V6.hex())
uni, m = ask(HOST, const._TYPE_AAAA)
rs = recs(m)
check(any(r.type == const._TYPE_AAAA and r.address == V6 for r in rs), "IPv6: the AAAA answered")
uni, m = ask(HOST, const._TYPE_A)
rs = recs(m)
nsec = [r for r in rs if r.type == const._TYPE_NSEC]
check(any(r.type == const._TYPE_AAAA for r in rs), "IPv6: an A lookup carries the AAAA too")
check(len(nsec) == 1 and set(nsec[0].rdtypes) == {const._TYPE_A, const._TYPE_AAAA}, "IPv6: NSEC names A and AAAA")
uni, m = ask(SVC, const._TYPE_PTR)
check(any(r.type == const._TYPE_AAAA for r in recs(m)), "IPv6: browsing gets the AAAA beside SRV and A")
uni, m = ask(HOST, const._TYPE_ANY)
types = [r.type for r in recs(m)]
check(const._TYPE_A in types and const._TYPE_AAAA in types, "IPv6: ANY for the host: A and AAAA")
p.stdin.close()
p.wait(timeout=5)
print("all passed" if not fails else "%d failed" % fails)
sys.exit(1 if fails else 0)
