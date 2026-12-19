// sendspin-link: the command line (options.h)
#include "options.h"

#include <getopt.h>

#include <cstdio>

#include "sendspin/client.h"
#include "util/text.h"

#ifndef SENDSPIN_LINK_VERSION
#define SENDSPIN_LINK_VERSION "dev"
#endif

namespace {

#ifdef SL_DEVICE
constexpr unsigned DEFAULT_WEB_PORT = 80;
#else
constexpr unsigned DEFAULT_WEB_PORT = 8080;   // a PC: no root needed
#endif

void usage(const char* p) {
    std::fprintf(stderr,
            "usage: %s [options]\n"
            "  -n NAME       name shown in Music Assistant (default: the board's, \"Echo Link\" on the Link)\n"
            "  -d DIR        its folder: the configuration (settings, identity, pairing) in DIR/config, the log in DIR/log\n"
            "                (default /data/sendspin-link)\n"
            "  -s URL        also dial this server (ws://host:port/sendspin)\n"
            "  -p PORT       our WebSocket port (default %u)\n"
            "  -l MS         output latency below the output, ms (default 0.3: the DAC's share of the measured round\n"
            "                trip, -L)\n"
            "  -c DEVICE     line-in capture: ALSA PCM device on card 0 (default 1, \"Line In Capture\"); -1 = no\n"
            "                source role\n"
            "  -i INPUT      auto (default: optical or coax when plugged, else RCA), rca, optical or coax\n"
            "  -t DBFS       signal-present threshold (default -50)\n"
            "  -k STEP       volume points per knob step (default 2)\n"
            "  -w PORT       the settings page's port (default %u; 0: none)\n"
            "  -e PORT       the ESPHome API's port, for Home Assistant (default 6053; 0: none)\n"
            "  -N FILE       the network settings, Linux on the Link (default /data/sendspin-link/config/network.conf)\n"
            "                (-n, -i, -t, -k: defaults; DIR/config/settings.conf, which the page writes, wins)\n"
            "  -m            no mDNS announcement\n"
            "  -H HOST       mDNS host name (default: the board's, echo-link on the Link: echo-link.local)\n"
            "  -b BOARD      link, sub, host or none instead of the one the device tree names (on a PC: host's\n"
            "                stand-ins with that board's settings and page)\n"
            "  -L            measure: the analog round trip with the line out wired to the line in, then exit\n"
            "  -v            info logging (-vv debug); note: info shows the Pairing PSK on first boot\n"
            "  -V            print the version and the Linux root level it needs (needs-root=N), then exit\n",
            p, sendspin::SendspinClientConfig::DEFAULT_SERVER_PORT, DEFAULT_WEB_PORT);
}

}  // namespace

// The output's latency: the DAC's own delay below the DMA.  Measured on the Link (sendspin-link -L, line out wired to
// line in): 1.745 ms round trip beyond the driver's figures, the DAC, the ADC and the CS8422's SRC
// together; 0.3 ms of it taken as the DAC's (a delta-sigma DAC's filter: tenths of a millisecond), the rest the
// capture's (alsa_capture.h CAPTURE_LATENCY_US).  An estimate of the split, not a measurement of it
Options::Options() : port(sendspin::SendspinClientConfig::DEFAULT_SERVER_PORT), web_port(DEFAULT_WEB_PORT) {}

bool parse_options(int argc, char** argv, Options* o, int* exit_code) {
    // getopt: at start, on the main thread alone
    for (int c; (c = getopt(argc, argv, "n:b:d:s:p:l:c:i:t:k:w:e:N:H:mLvVh")) != -1;) {   // NOLINT(concurrency-mt-unsafe)
        switch (c) {
            case 'n': o->name = optarg; break;
            case 'b': o->board = optarg; break;
            case 'd': o->state = optarg; break;
            case 's': o->server = optarg; break;
            case 'p': o->port = static_cast<unsigned>(sl::to_long(optarg, o->port)); break;
            case 'l': o->latency_ms = sl::to_double(optarg, o->latency_ms); break;
            case 'c': o->capdev = static_cast<int>(sl::to_long(optarg, o->capdev)); break;
            case 'i': o->input = optarg; break;
            case 't': o->threshold = sl::to_double(optarg, o->threshold); break;
            case 'k': o->knob_step = static_cast<int>(sl::to_long(optarg, o->knob_step)); break;
            case 'w': o->web_port = static_cast<unsigned>(sl::to_long(optarg, o->web_port)); break;
            case 'e': o->esphome_port = static_cast<unsigned>(sl::to_long(optarg, o->esphome_port)); break;
            case 'N': o->netconf = optarg; break;
            case 'm': o->mdns = false; break;
            case 'H': o->mdns_host = optarg; break;
            case 'L': o->probe = true; break;
            case 'v': o->verbose++; break;
            case 'V':   // the version, and that this binary runs here (link-update checks a new one with it), then
                        // the Linux root it needs (options.h ROOT_NEEDED)
                std::printf("%s\nneeds-root=%d\n", SENDSPIN_LINK_VERSION, ROOT_NEEDED);
                *exit_code = 0;
                return false;
            default:
                usage(argv[0]);
                *exit_code = c == 'h' ? 0 : 2;
                return false;
        }
    }
    if (o->latency_ms < 0) o->latency_ms = 0.3;
    return true;
}
