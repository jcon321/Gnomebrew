#include "spawn_names.h"

#include <cctype>

namespace
{
	bool Dropped(char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == '#'; }
}

std::string ConvertNameToLocal(std::string name)
{
	const std::string familiar = "`s familer";
	if (name.size() > familiar.size() && name.compare(name.size() - familiar.size(), std::string::npos, familiar) == 0)
		name.replace(name.size() - familiar.size(), std::string::npos, "`s familiar");
	return name;
}

std::string TrimName(const std::string &name)
{
	std::string out;
	for (char c : name)
		if (!Dropped(c))
			out.push_back(c == '_' ? ' ' : c);
	return ConvertNameToLocal(out);
}

std::string StripName(const std::string &name)
{
	std::string out;
	for (char c : name) {
		if (c == '\'')
			break;
		if (!Dropped(c) && c != '+' && c != '-')
			out.push_back(c == '_' ? ' ' : c);
	}
	return ConvertNameToLocal(out);
}
