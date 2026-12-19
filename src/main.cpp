// sendspin-link: a Sendspin player and line-in source for the Amazon Echo Link (MT8167) and its siblings, on sendspin-cpp, under Linux
// (the mainline kernel, an Alpine userspace).  app.h says what the parts are; this reads the command line.
#include <csignal>
#include <cstdio>

#include "app.h"
#include "options.h"

#ifdef SL_DEVICE
int latency_probe(int verbose);   // latency_probe.cpp
#endif

int main(int argc, char** argv) {
    Options o;
    int code = 0;
    if (!parse_options(argc, argv, &o, &code)) return code;
#ifdef SL_DEVICE
    if (o.probe) {   // (the Link's line out wired to its line in: no other board has both)
        if (resolve_board(o.board) == "link") return latency_probe(o.verbose);
        std::fprintf(stderr, "-L: the Echo Link's measurement, and this is not one\n");
        return 2;
    }
#endif
    signal(SIGINT, [](int) { App::quit(); });
    signal(SIGTERM, [](int) { App::quit(); });
    signal(SIGPIPE, SIG_IGN);
    App app(std::move(o));
    return app.run();
}
