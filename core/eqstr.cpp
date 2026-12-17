#include "eqstr.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace
{
	bool Same(const std::string &a, const char *b) // stricmp
	{
		size_t n = std::strlen(b);
		return a.size() == n && std::equal(a.begin(), a.end(), b, [](char x, char y) {
			return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
		});
	}
}

bool EqStr::Load(const std::string &path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return false;
	m_strings.clear();
	std::string line;
	int line_number = 0;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (++line_number <= 2)
			continue; // "EQST0002" and "0 <count>"
		size_t space = line.find(' ');
		if (space == std::string::npos || space == 0)
			continue;
		char *end = nullptr;
		unsigned long id = strtoul(line.c_str(), &end, 10);
		if (end != line.c_str() + space)
			continue;
		m_strings[static_cast<uint32_t>(id)] = line.substr(space + 1);
	}
	return !m_strings.empty();
}

std::string EqStr::Format(uint32_t id, const std::vector<std::string> &args) const
{
	auto it = m_strings.find(id);
	if (it == m_strings.end()) {
		std::string out = "[string " + std::to_string(id) + "]";
		for (const auto &arg : args)
			out += " " + arg;
		return out;
	}
	bool stop = false;
	std::string out = Expand(it->second, args, UINT32_MAX, 0, stop);
	return stop ? std::string() : out;
}

std::string EqStr::Resolve(uint32_t rule, const std::string &text, size_t &end) const
{
	// GrammarRulesClass::Resolve (@0054bf5c): what's in the parentheses, ten parts at most between
	// '|'s, put through English's rule 1 to 4 (the Korean, French and German ones are for those
	// clients, DAT_00799770); `end` is past the ')'.
	std::string parts[10];
	size_t at = 1, part = 0;
	for (; part < 10 && at < text.size() && text[at] != ')'; ++part) {
		while (at < text.size() && text[at] != '|' && text[at] != ')')
			parts[part].push_back(text[at++]);
		if (at < text.size() && text[at] == '|')
			++at;
	}
	end = std::min(at + 1, text.size());
	auto bad = [&](const std::string &name) { return Format(2302, {name}); }; // "Bad syntax in grammar rule %1"
	if (rule < 1 || rule > 4)
		return bad("");
	if (rule == 4) // RuleEn4: one of it, or more; only "one" is one, with the number read of it 1 too
		return Same(parts[0], "one") && std::atoi(parts[0].c_str()) != 1 ? parts[1] : parts[2];
	if (parts[0].empty() || !std::isalpha(static_cast<unsigned char>(parts[0][0])))
		return bad(std::to_string(rule));
	// RuleEn1 to 3: before a vowel, or an h, "an"; "An"; the third part rather than the second.
	bool vowel = std::strchr("aehiou", std::tolower(static_cast<unsigned char>(parts[0][0]))) != nullptr;
	return rule == 1 ? (vowel ? "an" : "a") : rule == 2 ? (vowel ? "An" : "A") : parts[vowel ? 2 : 1];
}

std::string EqStr::Expand(std::string text, const std::vector<std::string> &args, uint32_t within, int depth, bool &stop) const
{
	// orderedStringExpansion (@004f7ea2): %1..%9 the arguments, expanded themselves; %Tn the string
	// whose id is argument n, expanded with the same arguments; %#id that string; %Rn the rest of the
	// text expanded, then rule n of what's in the parentheses it starts with; %% a '%'. Past ten deep,
	// or a string or argument within itself, the whole line is empty (DAT_0078bcf0).
	if (++depth > 10) {
		stop = true;
		return "";
	}
	auto number_at = [&](size_t from) { // isAlphaNumeric, eight at most
		size_t end = from;
		while (end < text.size() && std::isalnum(static_cast<unsigned char>(text[end])) && end - from < 8)
			++end;
		return text.substr(from, end - from);
	};
	std::string out;
	auto inner = [&](const std::string &number) {
		uint32_t id = static_cast<uint32_t>(std::strtoul(number.c_str(), nullptr, 10));
		auto found = m_strings.find(id);
		if (id == within)
			stop = true;
		else if (found != m_strings.end())
			out += Expand(found->second, args, id, depth, stop);
	};
	for (size_t i = 0; i < text.size() && !stop; ++i) {
		char next = i + 1 < text.size() ? text[i + 1] : '\0';
		if (text[i] != '%') {
			out.push_back(text[i]);
			continue;
		}
		if (next >= '0' && next <= '9') {
			uint32_t n = static_cast<uint32_t>(next - '0');
			if (n >= 1 && n <= args.size()) {
				if (n == within)
					stop = true;
				else
					out += Expand(args[n - 1], args, n, depth, stop);
			}
			++i;
		}
		else if (next == 'T' && i + 2 < text.size() && text[i + 2] >= '1' && text[i + 2] <= '9') {
			size_t arg = static_cast<size_t>(text[i + 2] - '1');
			if (arg < args.size() && !args[arg].empty())
				inner(args[arg]);
			i += 2;
		}
		else if (next == 'R' && !number_at(i + 2).empty()) {
			std::string number = number_at(i + 2);
			std::string rest = Expand(text.substr(i + 2 + number.size()), args, UINT32_MAX, depth, stop);
			size_t end = 0;
			out += Resolve(static_cast<uint32_t>(std::strtoul(number.c_str(), nullptr, 10)), rest, end);
			text = rest.substr(end);
			i = static_cast<size_t>(-1); // on from after the parentheses
		}
		else if (next == '#') {
			std::string number = number_at(i + 2);
			if (number.empty())
				out += "%#";
			else
				inner(number);
			i += 1 + number.size();
		}
		else if (next == '%') {
			out.push_back('%');
			++i;
		}
		else
			out.push_back('%');
	}
	return out;
}
