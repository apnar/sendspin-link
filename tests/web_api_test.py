#!/usr/bin/env python3
"""The settings page's HTTP routes against the host build: what the server itself enforces.

Runs build-host/sendspin-link with its own state folder and ports, then checks, with plain HTTP (no browser):
  - the Host header must name the device (421 otherwise; a DNS-rebinding site's name is refused)
  - a POST, the backup and the diagnostics need the X-Sendspin-Link header (403 otherwise)
  - the page's password: 401 without it or with a wrong one, 200 with it; five different wrong ones lock it for a
    minute for that address (429), the same wrong one repeated counts once, another address is not locked,
    a request with no credentials at all (a browser asking) does not count
  - the backup and diagnostics carry no password, the backup names the unit
  - /api/control checks its values; an upload over 64 MB is refused before a byte is read (413)
  - a body over 16 kB is refused (413), an unknown route is 404, GET-only routes refuse other methods
  - the setup access point, judged by the client's address (127.0.0.3 stands for its network, whichever of the
    server's addresses it dials): only the setup routes, also with a page password (403, never a password prompt)
  - SSH keys: a bad key refused at once; with the page password one added, listed and removed as jobs
  - the press gate as on the Link (SL_TEST_GATES=1; <state>/test-press is the button): the first page password
    waits for a press, and is not set without one; a backup's password is not restored onto a page without one
Uses only the standard library.
    tests/web_api_test.py [build-host/sendspin-link]
"""
import base64, http.client, json, os, shutil, signal, subprocess, sys, tempfile, time, urllib.parse

BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "build-host", "sendspin-link")
WEB, SS = 18082, 18930
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def req(method, path, body=None, headers=None, host="127.0.0.1", src="127.0.0.1", to="127.0.0.1"):
    """(status, body text, headers) of one request; the header X-Sendspin-Link only when given; src: the client's
    address (any of 127/8 on Linux: another client for the lockout); to: the server's (127.0.0.3: the access point)"""
    c = http.client.HTTPConnection(to, WEB, timeout=10, source_address=(src, 0))
    h = {"Host": host}
    h.update(headers or {})
    if body is not None and "Content-Type" not in h:
        h["Content-Type"] = "application/x-www-form-urlencoded"
    c.request(method, path, body=body, headers=h)
    r = c.getresponse()
    text = r.read().decode("utf-8", "replace")
    c.close()
    return r.status, text, dict(r.getheaders())


X = {"X-Sendspin-Link": "1"}


def auth(pw):
    return {"Authorization": "Basic " + base64.b64encode(b"user:" + pw.encode()).decode()}


def main(state):
    # the Host check
    check(req("GET", "/api/status")[0] == 200, "status with the device's address as Host")
    check(req("GET", "/api/status", host="evil.example")[0] == 421, "a foreign Host name: 421 (DNS rebinding)")
    check(req("GET", "/api/status", host="localhost:%d" % WEB)[0] == 200, "localhost with a port: accepted")
    s, _, h = req("GET", "/")
    csp = h.get("Content-Security-Policy", "")
    check(s == 200 and "default-src 'none'" in csp and "frame-ancestors 'none'" in csp
          and h.get("X-Content-Type-Options") == "nosniff", "the page: a Content-Security-Policy, nosniff")
    # IPv6: the page answers on ::1 too (one socket for both), an IPv6 literal as Host taken
    try:
        c = http.client.HTTPConnection("::1", WEB, timeout=10)
        c.request("GET", "/api/status", headers={"Host": "[::1]:%d" % WEB})
        s6 = c.getresponse().status
        c.close()
    except OSError as e:
        s6 = str(e)
    check(s6 == 200, "IPv6: status on [::1] (%s)" % s6)

    # the header on changes, the backup and the diagnostics
    check(req("POST", "/api/settings", "knob_step=3")[0] == 403, "POST without the header: 403")
    s, t, _ = req("POST", "/api/settings", "knob_step=3", X)
    check(s == 200 and json.loads(t)["ok"], "POST with the header: saved")
    check(req("GET", "/api/backup")[0] == 403, "backup without the header: 403")
    check(req("GET", "/api/diagnostics")[0] == 403, "diagnostics without the header: 403")
    s, t, h = req("GET", "/api/backup", headers=X)
    check(s == 200 and t.startswith("# sendspin-link backup:") and "; unit echo-link" in t.splitlines()[0],
          "backup: its header names the unit")
    check("attachment" in h.get("Content-Disposition", ""), "backup: a download")
    s, t, _ = req("GET", "/api/diagnostics", headers=X)
    check(s == 200 and "== status" in t and "== player log" in t, "diagnostics: status and log sections")

    # /api/control's checks
    s, t, _ = req("POST", "/api/control", "action=volume&volume=101", X)
    check(s == 200 and not json.loads(t)["ok"], "control: volume 101 refused")
    s, t, _ = req("POST", "/api/control", "action=launch", X)
    check(s == 200 and not json.loads(t)["ok"], "control: an unknown action refused")
    s, t, _ = req("POST", "/api/control", "action=volume&volume=40", X)
    check(s == 200 and json.loads(t)["ok"], "control: volume 40 taken")
    check(wait(lambda: json.loads(req("GET", "/api/status")[1])["volume"] == 40), "control: the volume follows")

    # sizes and routes
    s = req("POST", "/api/settings", "x=" + "a" * 17000, X)[0]
    check(s == 413, "a body over 16 kB: 413 (got %d)" % s)
    check(req("GET", "/nothing-here")[0] == 404, "unknown route: 404")
    check(req("PUT", "/api/settings", "a=b", X)[0] == 405, "PUT: 405")
    s, t2, _ = req("POST", "/api/setup/join", "wifi_ssid=x&wifi_password=12345678", X)
    check(s == 200 and not json.loads(t2)["ok"] and "not on" in json.loads(t2)["errors"], "setup join without the access point: refused")

    # an upload bigger than the limit, refused from its Content-Length (the host build has no updates: the route is
    # the Link's; here it must at least not take the body).  Before the password: an answer of the size check or the
    # route, not of the lockout
    c = http.client.HTTPConnection("127.0.0.1", WEB, timeout=10)
    c.putrequest("POST", "/api/update/upload", skip_host=True)
    c.putheader("Host", "127.0.0.1")
    c.putheader("X-Sendspin-Link", "1")
    c.putheader("Content-Length", str(80 * 1024 * 1024))
    c.endheaders()
    s = c.getresponse().status
    c.close()
    check(s in (404, 413), "an oversized upload is not taken (%d)" % s)

    # the setup access point (open to anyone in range): only the setup routes, other names sent to the page.  A
    # client from its network (AP) is held to that whichever of the server's addresses it dials (to=)
    AP = "127.0.0.3"
    for to in ("127.0.0.1", "127.0.0.4"):
        check(req("GET", "/api/status", src=AP, to=to)[0] == 200, "access point (to %s): the status served" % to)
        check(req("GET", "/", src=AP, to=to)[0] == 200, "access point (to %s): the page served" % to)
        check(req("POST", "/api/settings", "knob_step=2", X, src=AP, to=to)[0] == 403,
              "access point (to %s): a setting refused (403)" % to)
        check(req("POST", "/api/settings", "web_password=x", X, src=AP, to=to)[0] == 403,
              "access point (to %s): a password refused (403)" % to)
        check(req("POST", "/api/network", "hostname=x", X, src=AP, to=to)[0] == 403,
              "access point (to %s): a network change refused" % to)
        check(req("GET", "/api/log", src=AP, to=to)[0] == 403, "access point (to %s): the log refused" % to)
    s, t, _ = req("GET", "/api/settings", src=AP)
    check(s == 200 and "ssh_keys" not in json.loads(t), "access point, no password: the settings readable, no SSH keys")
    check("ssh_keys" in json.loads(req("GET", "/api/settings")[1]), "the LAN: the SSH keys listed")
    s, _, h = req("GET", "/generate_204", src=AP, host="connectivitycheck.gstatic.com")
    check(s == 302 and h.get("Location") == "http://10.94.173.1/", "access point: a foreign name sent to the page (302)")
    s, t2, _ = req("POST", "/api/setup/join", "wifi_ssid=x&wifi_password=12345678", X, src=AP)
    check(s == 200 and "not on" in json.loads(t2)["errors"], "access point: the join route served")

    # a backup's page password is not restored onto a page that has none
    s, t, _ = req("POST", "/api/restore", "backup=" + urllib.parse.quote("# sendspin-link backup: x; unit echo-link\n"
                                                                         "[settings]\nweb_password=from-file\n"), X)
    r = json.loads(t) if s == 200 else {}
    check(r.get("ok") and r.get("password_skipped"), "restore: the backup's password skipped (%s)" % t[:120])
    check(req("GET", "/api/status")[0] == 200, "restore: still no password")

    # a guarded action (the PC build's stand-ins): without a password it waits for the button, and runs on the press
    s, t, _ = req("POST", "/api/update/rollback", "", X)
    r = json.loads(t)
    check(s == 200 and r.get("press"), "rollback without a password: a press asked for")
    open(os.path.join(state, "test-press"), "w").write("1")
    done = lambda i: (json.loads(req("GET", "/api/status")[1]).get("press_done") or {}).get("id") == i
    check(wait(lambda: done(r["id"]), 5), "rollback: done on the press")
    s, t, _ = req("POST", "/api/factory-reset", "confirm=erase", X)
    check(s == 200 and json.loads(t).get("press"), "factory reset without a password: a press asked for")
    # the second request: a good SSH key, without a password, while the reset waits: gated like it (both cancelled),
    # nothing written
    blob = base64.b64encode(b"\0\0\0\x0bssh-ed25519\0\0\0\x20" + b"k" * 32).decode()
    keys = os.path.join(state, "config", "ssh", "authorized_keys")
    s, t, _ = req("POST", "/api/ssh-keys", "action=add&key=" + urllib.parse.quote("ssh-ed25519 %s nopw@pc" % blob), X)
    check(s == 200 and "cancelled" in json.loads(t).get("errors", ""), "a second request while one waits: both cancelled")
    check(not os.path.exists(keys) or open(keys).read() == "", "ssh key without a password and no press: nothing written")

    # SSH keys: a bad key is refused at once, without asking for the button
    s, t, _ = req("POST", "/api/ssh-keys", "action=add&key=" + urllib.parse.quote("ssh-dss AAAA x"), X)
    r = json.loads(t)
    check(s == 200 and not r.get("ok") and not r.get("press"), "ssh key: a bad key refused at once, no press")

    # the first password waits for the button (gates as on the Link); nothing is set without the press
    s, t, _ = req("POST", "/api/settings", "web_password=s3cret-pw", X)
    r = json.loads(t)
    check(s == 200 and r.get("press") and r.get("id"), "the first password: a press asked for")
    time.sleep(0.5)
    st = json.loads(req("GET", "/api/status")[1])
    check(st.get("press", {}).get("id") == r.get("id"), "the status shows the wait")
    check(req("GET", "/api/status")[0] == 200, "no press yet: no password yet")
    open(os.path.join(state, "test-press"), "w").write("1")
    check(wait(lambda: req("GET", "/api/status")[0] == 401, 5), "the press sets it: the page asks for it now")
    s, _, h = req("GET", "/api/status")
    check(s == 401 and "Basic" in h.get("WWW-Authenticate", ""), "no credentials: 401 with a Basic challenge")
    check(req("GET", "/api/status", headers=auth("s3cret-pw"))[0] == 200, "the right password: 200")
    settings = json.loads(req("GET", "/api/settings", headers=auth("s3cret-pw"))[1])
    check("web_password" not in settings["settings"] and settings["settings"]["password_set"], "the password never sent back")
    s, t, _ = req("GET", "/api/backup", headers={**X, **auth("s3cret-pw")})
    check(s == 200 and "s3cret-pw" not in t and "web_password" not in t, "backup without secrets: no password in it")
    s, t, _ = req("GET", "/api/backup?secrets=1", headers={**X, **auth("s3cret-pw")})
    check(s == 200 and "web_password=s3cret-pw" in t, "backup with secrets (asked, password given): the password in it")
    s, t, _ = req("GET", "/api/diagnostics", headers={**X, **auth("s3cret-pw")})
    check(s == 200 and "s3cret-pw" not in t, "diagnostics: no password in it")
    check(req("GET", "/api/status", src=AP)[0] == 200, "access point with a password: the status without it")
    check(req("GET", "/api/settings", src=AP)[0] == 403, "access point with a password: the settings refused (403)")
    check(req("GET", "/api/settings", headers=auth("s3cret-pw"), src=AP)[0] == 403,
          "access point with a password: refused even with it (it would cross an open network)")
    s, t, _ = req("POST", "/api/settings", "web_password=other-pw", {**X, **auth("s3cret-pw")})
    check(s == 200 and json.loads(t).get("ok") and not json.loads(t).get("press"),
          "changing a password (with it): no press needed")
    s, t, _ = req("POST", "/api/settings", "web_password=s3cret-pw", {**X, **auth("other-pw")})
    check(s == 200 and json.loads(t).get("ok"), "and back")
    # with a password a guarded action needs no press: a background job, its answer in the status
    s, t, _ = req("POST", "/api/update/rollback", "", {**X, **auth("s3cret-pw")})
    r = json.loads(t)
    check(s == 200 and r.get("job") and not r.get("press"), "rollback with the password: a job, no press")
    st = lambda: json.loads(req("GET", "/api/status", headers=auth("s3cret-pw"))[1])
    check(wait(lambda: (st().get("press_done") or {}).get("id") == r.get("job"), 5), "the job's answer in the status")
    # SSH keys, with the password: adding and removing one are jobs like any hand-over (without one they wait for the
    # button, as the rollback above)
    A = {**X, **auth("s3cret-pw")}
    s, t, _ = req("POST", "/api/ssh-keys", "action=add&key=" + urllib.parse.quote("ssh-ed25519 %s owner@pc\n" % blob), A)
    r = json.loads(t)
    check(s == 200 and r.get("job") and wait(lambda: (st().get("press_done") or {}).get("id") == r.get("job"), 5),
          "ssh key: added (a job)")
    check(os.path.exists(keys) and open(keys).read() == "ssh-ed25519 %s owner@pc\n" % blob, "ssh key: in the file, one line")
    ks = json.loads(req("GET", "/api/settings", headers=auth("s3cret-pw"))[1]).get("ssh_keys", [])
    check(len(ks) == 1 and ks[0]["comment"] == "owner@pc" and ks[0]["type"] == "ssh-ed25519", "ssh key: listed")
    s, t, _ = req("POST", "/api/ssh-keys", "action=add&key=" + urllib.parse.quote("ssh-ed25519 %s again" % blob), A)
    check(s == 200 and "in already" in json.loads(t).get("errors", ""), "ssh key: the same key again refused")
    s, t, _ = req("POST", "/api/ssh-keys", "action=remove&index=0&id=other", A)
    check(s == 200 and "changed" in json.loads(t).get("errors", ""), "ssh key: a remove naming another key refused")
    s, t, _ = req("POST", "/api/ssh-keys", "action=remove&index=0&id=" + urllib.parse.quote(ks[0]["id"]), A)
    r = json.loads(t)
    check(s == 200 and r.get("job") and wait(lambda: (st().get("press_done") or {}).get("id") == r.get("job"), 5)
          and open(keys).read() == "", "ssh key: removed (a job)")
    # a key file larger than the page edits (hand-written) is refused, not cut short
    big = "".join("# a hand-written comment line %05d\n" % i for i in range(1600))
    open(keys, "w").write(big)
    s, t, _ = req("POST", "/api/ssh-keys", "action=add&key=" + urllib.parse.quote("ssh-ed25519 %s owner@pc" % blob), A)
    check(s == 200 and "larger" in json.loads(t).get("errors", "") and open(keys).read() == big,
          "ssh key: a key file larger than the page edits refused, left as it was")
    open(keys, "w").write("")
    for _ in range(3):
        req("GET", "/api/status")   # browsers asking: not counted
    for _ in range(6):   # a tab still on an old password: the same wrong one again and again counts once
        req("GET", "/api/status", headers=auth("old-pw"))
    check(req("GET", "/api/status", headers=auth("s3cret-pw"))[0] == 200, "one wrong password repeated: not locked")
    for i in range(3):
        check(req("GET", "/api/status", headers=auth("wrong%d" % i))[0] == 401, "wrong password %d: 401" % (i + 2))
    check(req("GET", "/api/status", headers=auth("s3cret-pw"))[0] == 200, "after four wrong ones the right one still works")
    check(req("GET", "/api/status", headers=auth("wrong4"))[0] == 401, "the fifth wrong one: 401")
    check(req("GET", "/api/status", headers=auth("s3cret-pw"))[0] == 429, "then locked: even the right one gets 429")
    check(req("GET", "/api/status", headers=auth("s3cret-pw"), src="127.0.0.2")[0] == 200,
          "another address is not locked out")



def wait(pred, secs=3.0):
    end = time.time() + secs
    while time.time() < end:
        try:
            if pred():
                return True
        except Exception:
            pass
        time.sleep(0.1)
    return False


def update_source(state):
    """The update settings on a fresh server (its own button-press quota): where updates come from and whether their
    signatures are checked decide what Install may put on the Link, so without a page password a change of them waits
    for the button; their values are checked"""
    X = {"X-Sendspin-Link": "1"}
    st = json.loads(req("GET", "/api/settings")[1])["settings"]
    check(st.get("update_verify") == "on" and st.get("update_repo") == "" and st.get("update_key") == "",
          "update settings: signatures checked, the project's repository, no key of one's own (the defaults)")
    s, t, _ = req("POST", "/api/settings", "update_verify=off", X)
    r = json.loads(t)
    check(s == 200 and r.get("press"), "update settings without a password: signatures off waits for the button")
    check(json.loads(req("GET", "/api/settings")[1])["settings"]["update_verify"] == "on", "update settings: not changed before the press")
    open(os.path.join(state, "test-press"), "w").write("1")
    done = lambda i: (json.loads(req("GET", "/api/status")[1]).get("press_done") or {}).get("id") == i
    check(wait(lambda: done(r["id"]), 5) and
          json.loads(req("GET", "/api/settings")[1])["settings"]["update_verify"] == "off", "update settings: changed on the press")
    s, t, _ = req("POST", "/api/settings", "update_verify=off&led_brightness=30", X)
    check(s == 200 and json.loads(t).get("ok") and not json.loads(t).get("press"),
          "update settings: saving them unchanged with another setting needs no press")
    for body, what in (("update_repo=" + urllib.parse.quote("a/b/c"), "a repository with two slashes"),
                       ("update_repo=" + urllib.parse.quote("../x"), "a repository going up"),
                       ("update_key=" + urllib.parse.quote("RWnotakey"), "a key that is not one")):
        s, t, _ = req("POST", "/api/settings", body, X)
        r = json.loads(t)
        check(s == 200 and not r.get("ok") and not r.get("press"), "update settings: %s refused at once" % what)
    key = base64.b64encode(b"Ed" + b"\x01" * 40).decode()   # (the bytes "Ed" encode as "RW")
    s, t, _ = req("POST", "/api/settings", "update_key=" + urllib.parse.quote("RWZ" + key[3:]), X)
    check(s == 200 and not json.loads(t).get("ok"), "update settings: a key whose bytes do not start with Ed refused")
    # a backup cannot change them without a password: left out of the restore, and said so; the rest restored
    s, t, _ = req("POST", "/api/restore", "backup=" + urllib.parse.quote(
        "# sendspin-link backup: x; unit echo-link\n[settings]\nupdate_verify=on\nupdate_repo=evil/fork\n"
        "update_key=%s\nled_brightness=55\n" % key), X)
    r = json.loads(t) if s == 200 else {}
    st = json.loads(req("GET", "/api/settings")[1])["settings"]
    check(r.get("ok") and "update_repo" in r.get("update_skipped", "") and "update_key" in r.get("update_skipped", "")
          and st["update_repo"] == "" and st["update_key"] == "" and st["led_brightness"] == "55",
          "restore without a password: the update source left out (said so), the rest restored (%s)" % t[:160])
    s, t, _ = req("POST", "/api/settings", "update_repo=me%2Fmy-link&update_key=" + urllib.parse.quote(key), X)
    r = json.loads(t)
    open(os.path.join(state, "test-press"), "w").write("1")
    check(s == 200 and r.get("press") and wait(lambda: done(r["id"]), 5), "update settings: a repository and a key, on the press")
    st = json.loads(req("GET", "/api/settings")[1])["settings"]
    check(st["update_repo"] == "me/my-link" and st["update_key"] == key, "update settings: kept as given")
    kf = os.path.join(state, "config", "update-key.pub")
    check(os.path.exists(kf) and key in open(kf).read(), "update settings: the key written to config/update-key.pub")
    # with a page password the password vouches: saved at once, a restore takes them too
    s, t, _ = req("POST", "/api/settings", "web_password=pw-2", X)
    r = json.loads(t)
    open(os.path.join(state, "test-press"), "w").write("1")
    check(s == 200 and r.get("press") and wait(lambda: req("GET", "/api/status")[0] == 401, 5),
          "update settings: a page password (set on the press: the page asks for it now)")
    A = {**X, **auth("pw-2")}
    s, t, _ = req("POST", "/api/settings", "update_repo=&update_key=", A)
    st = json.loads(req("GET", "/api/settings", headers=auth("pw-2"))[1])["settings"]
    check(s == 200 and json.loads(t).get("ok") and not json.loads(t).get("press") and st["update_repo"] == ""
          and st["update_key"] == "" and not os.path.exists(kf),
          "update settings with the password: saved at once (empty: the project's), the key file gone")


def second_server(f):
    """f(state) against a fresh server on other ports"""
    global WEB
    state = tempfile.mkdtemp(prefix="ssl-web2-")
    log = open(os.path.join(state, "log"), "w")
    env = dict(os.environ, SL_TEST_SETUP_AP_NET="127.0.0.3/32", SL_TEST_GATES="1")
    web, WEB = WEB, WEB + 7
    p = subprocess.Popen([BIN, "-m", "-p", str(SS + 7), "-w", str(WEB), "-e", "0", "-d", state], stdout=log,
                         stderr=log, env=env)
    try:
        if wait(lambda: req("GET", "/api/status")[0] == 200, 10):
            f(state)
        else:
            check(False, "the second server answers")
    finally:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
        log.close()
        WEB = web
        if fails:
            print(open(os.path.join(state, "log")).read()[-3000:])
        shutil.rmtree(state, ignore_errors=True)


def run():
    state = tempfile.mkdtemp(prefix="ssl-web-")
    log = open(os.path.join(state, "log"), "w")
    # (127.0.0.3 stands for the setup access point's network; the press gate on, as on the Link)
    env = dict(os.environ, SL_TEST_SETUP_AP_NET="127.0.0.3/32", SL_TEST_GATES="1")
    p = subprocess.Popen([BIN, "-m", "-p", str(SS), "-w", str(WEB), "-e", "0", "-d", state], stdout=log, stderr=log,
                         env=env)
    try:
        if not wait(lambda: req("GET", "/api/status")[0] == 200, 10):
            check(False, "the page answers")
        else:
            main(state)
    finally:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
        log.close()
        if fails:
            print(open(os.path.join(state, "log")).read()[-3000:])
        shutil.rmtree(state, ignore_errors=True)
    second_server(update_source)
    print("all passed" if not fails else f"{fails} failed")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    run()
