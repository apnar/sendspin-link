// sendspin-link: a Sendspin player and line-in source for the Amazon Echo Link (MT8167), on sendspin-cpp, under Linux
// (the mainline kernel, an Alpine userspace).  app.h says what the parts are; this reads the command line.
#include <csignal>

#include "app.h"
#include "options.h"

#ifdef SL_LINK_HW
int latency_probe(int verbose);   // latency_probe.cpp
#endif

int main(int argc, char** argv) {
    Options o;
    int code = 0;
    if (!parse_options(argc, argv, &o, &code)) return code;
#ifdef SL_LINK_HW
    if (o.probe) return latency_probe(o.verbose);
#endif
    signal(SIGINT, [](int) { App::quit(); });
    signal(SIGTERM, [](int) { App::quit(); });
    signal(SIGPIPE, SIG_IGN);
    App app(std::move(o));
    return app.run();
}
