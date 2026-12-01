#pragma once

// A small JSON reader (RFC 8259), enough for GitHub's release list: objects, arrays, strings
// (\uXXXX and surrogate pairs to UTF-8), numbers, true, false, null.

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sp
{
	class Json
	{
	public:
		enum class Type { Null, Bool, Number, String, Array, Object };

		static bool Parse(const std::string &text, Json &out, std::string &error);

		Type type = Type::Null;
		bool boolean = false;
		double number = 0;
		std::string string;
		std::vector<Json> array;
		std::map<std::string, Json> object;

		// The member (a null when it isn't there, or this isn't an object).
		const Json &operator[](const std::string &key) const;
		std::string Str(const std::string &key) const;     // a member string, else ""
		double Num(const std::string &key) const;          // a member number, else 0
		bool Bool(const std::string &key) const;           // a member true, else false
	};
}
