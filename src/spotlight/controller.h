// Session controller: the resident process that owns the toolkit overlay and
// answers the command line, matching cutefish_spotlight/controller.py.
#pragma once

#include "engine.h"
#include "json_util.h"
#include "platform.h"

#include <string>
#include <string_view>
#include <vector>

namespace spotlight {

// The search sources, in the order the overlay indexes them.
extern const std::vector<std::string> kModes;

// The overlay executable, overridable through SPOTLIGHT_OVERLAY for tests.
std::string overlay_path();

// One result as the overlay draws it.
Json row(const SearchResult& result, std::string_view text);
// The excerpt the overlay shows on demand.
Json preview(const SearchResult& result);
// mailto: URI with the address, subject and body percent-encoded.
std::string mail_uri(const std::string& address, const std::string& subject,
                     const std::string& body);

int run_overlay();
int controller_main(int argc, char** argv);

} // namespace spotlight
