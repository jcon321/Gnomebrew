#include "login_guard.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

#include <algorithm>
#include <cctype>
#include <set>
#include <vector>

namespace
{
	// TAKP's domains: the name itself and everything under it.
	const char *const DeniedDomains[] = {"takproject.net"};
	// Names whose current addresses are denied too (looked up as a connection's checked).
	const char *const DeniedLookups[] = {"loginserver.takproject.net"};
	// loginserver.takproject.net's address when this was written: caught even when the lookup
	// above can't be made.
	const char *const DeniedAddresses[] = {"70.35.159.18"};

	std::string Normalize(const std::string &host)
	{
		std::string out;
		for (char c : host)
			if (!std::isspace(static_cast<unsigned char>(c)))
				out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		while (!out.empty() && out.back() == '.')
			out.pop_back();
		// [::1] style
		if (out.size() > 2 && out.front() == '[' && out.back() == ']')
			out = out.substr(1, out.size() - 2);
		return out;
	}

	std::string Message(const std::string &host)
	{
		return host + " is The Al'kabor Project's live server, which Gnomebrew doesn't connect to. Use your own "
		              "server, or Single Player.";
	}

	// The host's IPv4 and IPv6 addresses, as text (empty when it doesn't resolve).
	std::set<std::string> Addresses(const std::string &host)
	{
#ifdef _WIN32
		static bool started = [] {
			WSADATA data;
			return WSAStartup(MAKEWORD(2, 2), &data) == 0;
		}();
		(void)started;
#endif
		std::set<std::string> out;
		addrinfo hints{};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = SOCK_DGRAM;
		addrinfo *list = nullptr;
		if (getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0)
			return out;
		for (addrinfo *a = list; a; a = a->ai_next) {
			char text[64] = {};
			if (a->ai_family == AF_INET)
				inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(a->ai_addr)->sin_addr, text, sizeof(text));
			else if (a->ai_family == AF_INET6)
				inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6 *>(a->ai_addr)->sin6_addr, text, sizeof(text));
			if (text[0])
				out.insert(text);
		}
		freeaddrinfo(list);
		return out;
	}
}

std::string LoginGuard::DeniedByName(const std::string &host)
{
	std::string name = Normalize(host);
	if (name.empty())
		return "";
	for (const char *domain : DeniedDomains) {
		std::string d = domain;
		if (name == d || (name.size() > d.size() && name.compare(name.size() - d.size(), d.size(), d) == 0 &&
		                     name[name.size() - d.size() - 1] == '.'))
			return Message(host);
	}
	for (const char *address : DeniedAddresses)
		if (name == address)
			return Message(host);
	return "";
}

std::string LoginGuard::Check(const std::string &host)
{
	std::string why = DeniedByName(host);
	if (!why.empty())
		return why;
	std::string name = Normalize(host);
	if (name.empty() || name == "localhost" || name == "127.0.0.1" || name == "::1")
		return "";
	std::set<std::string> mine = Addresses(name);
	if (mine.empty())
		return ""; // it won't connect either
	std::set<std::string> denied(std::begin(DeniedAddresses), std::end(DeniedAddresses));
	for (const char *lookup : DeniedLookups)
		for (const auto &address : Addresses(lookup))
			denied.insert(address);
	for (const auto &address : mine)
		if (denied.count(address))
			return Message(host);
	return "";
}
