#pragma once

// The login servers Gnomebrew won't connect to: The Al'kabor Project's live ones (ours, not
// eqgame's). Gnomebrew is a client of its own, and TAKP's servers are for the real one.
//
// A server's denied when its name is a denied domain or under one (takproject.net,
// loginserver.takproject.net...), when it's one of the built-in addresses, or when it resolves
// to an address a denied name resolves to now (so an IP typed in, or another name pointing there,
// is caught after TAKP moves too). LoginSession::Begin checks every connection; the setup panel
// checks the name as it's typed.

#include <string>

namespace LoginGuard
{
	// Why `host` is denied (a message for the player), or empty. Names and built-in addresses only:
	// no network, for checking as it's typed.
	std::string DeniedByName(const std::string &host);
	// The same, and then the host's addresses against the denied names' (DNS lookups, so it can
	// take a moment). For connecting.
	std::string Check(const std::string &host);
}
