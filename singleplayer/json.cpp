#include "json.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace
{
	struct Reader
	{
		const std::string &text;
		size_t at = 0;
		std::string error;
		int depth = 0;

		void Space()
		{
			while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
				++at;
		}

		bool Fail(const std::string &why)
		{
			if (error.empty())
				error = why + " at " + std::to_string(at);
			return false;
		}

		bool Literal(const char *word)
		{
			size_t n = std::strlen(word);
			if (text.compare(at, n, word) != 0)
				return Fail("bad literal");
			at += n;
			return true;
		}

		static void Utf8(uint32_t c, std::string &out)
		{
			if (c < 0x80)
				out += static_cast<char>(c);
			else if (c < 0x800) {
				out += static_cast<char>(0xc0 | (c >> 6));
				out += static_cast<char>(0x80 | (c & 0x3f));
			}
			else if (c < 0x10000) {
				out += static_cast<char>(0xe0 | (c >> 12));
				out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
				out += static_cast<char>(0x80 | (c & 0x3f));
			}
			else {
				out += static_cast<char>(0xf0 | (c >> 18));
				out += static_cast<char>(0x80 | ((c >> 12) & 0x3f));
				out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
				out += static_cast<char>(0x80 | (c & 0x3f));
			}
		}

		bool Hex4(uint32_t &value)
		{
			if (at + 4 > text.size())
				return Fail("short \\u escape");
			value = 0;
			for (int i = 0; i < 4; ++i) {
				char c = text[at++];
				value <<= 4;
				if (c >= '0' && c <= '9')
					value |= static_cast<uint32_t>(c - '0');
				else if (c >= 'a' && c <= 'f')
					value |= static_cast<uint32_t>(c - 'a' + 10);
				else if (c >= 'A' && c <= 'F')
					value |= static_cast<uint32_t>(c - 'A' + 10);
				else
					return Fail("bad \\u escape");
			}
			return true;
		}

		bool String(std::string &out)
		{
			++at; // the opening quote
			while (at < text.size()) {
				char c = text[at++];
				if (c == '"')
					return true;
				if (c != '\\') {
					out += c;
					continue;
				}
				if (at >= text.size())
					break;
				char e = text[at++];
				switch (e) {
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u': {
					uint32_t c1 = 0;
					if (!Hex4(c1))
						return false;
					if (c1 >= 0xd800 && c1 < 0xdc00 && at + 1 < text.size() && text[at] == '\\' && text[at + 1] == 'u') {
						at += 2;
						uint32_t c2 = 0;
						if (!Hex4(c2))
							return false;
						c1 = 0x10000 + ((c1 - 0xd800) << 10) + (c2 - 0xdc00);
					}
					Utf8(c1, out);
					break;
				}
				default:
					return Fail("bad escape");
				}
			}
			return Fail("unterminated string");
		}

		bool Value(sp::Json &out)
		{
			if (++depth > 200)
				return Fail("nested too deep");
			Space();
			if (at >= text.size())
				return Fail("unexpected end");
			char c = text[at];
			bool ok = true;
			if (c == '{') {
				out.type = sp::Json::Type::Object;
				++at;
				Space();
				if (at < text.size() && text[at] == '}')
					++at;
				else
					for (;;) {
						Space();
						if (at >= text.size() || text[at] != '"') {
							ok = Fail("expected a key");
							break;
						}
						std::string key;
						if (!String(key)) {
							ok = false;
							break;
						}
						Space();
						if (at >= text.size() || text[at] != ':') {
							ok = Fail("expected ':'");
							break;
						}
						++at;
						if (!Value(out.object[key])) {
							ok = false;
							break;
						}
						Space();
						if (at < text.size() && text[at] == ',') {
							++at;
							continue;
						}
						if (at < text.size() && text[at] == '}') {
							++at;
							break;
						}
						ok = Fail("expected ',' or '}'");
						break;
					}
			}
			else if (c == '[') {
				out.type = sp::Json::Type::Array;
				++at;
				Space();
				if (at < text.size() && text[at] == ']')
					++at;
				else
					for (;;) {
						out.array.emplace_back();
						if (!Value(out.array.back())) {
							ok = false;
							break;
						}
						Space();
						if (at < text.size() && text[at] == ',') {
							++at;
							continue;
						}
						if (at < text.size() && text[at] == ']') {
							++at;
							break;
						}
						ok = Fail("expected ',' or ']'");
						break;
					}
			}
			else if (c == '"') {
				out.type = sp::Json::Type::String;
				ok = String(out.string);
			}
			else if (c == 't') {
				out.type = sp::Json::Type::Bool;
				out.boolean = true;
				ok = Literal("true");
			}
			else if (c == 'f') {
				out.type = sp::Json::Type::Bool;
				ok = Literal("false");
			}
			else if (c == 'n')
				ok = Literal("null");
			else if (c == '-' || (c >= '0' && c <= '9')) {
				out.type = sp::Json::Type::Number;
				char *end = nullptr;
				out.number = std::strtod(text.c_str() + at, &end);
				size_t used = static_cast<size_t>(end - (text.c_str() + at));
				if (used == 0)
					ok = Fail("bad number");
				at += used;
			}
			else
				ok = Fail("unexpected character");
			--depth;
			return ok;
		}
	};
}

bool sp::Json::Parse(const std::string &text, Json &out, std::string &error)
{
	out = Json{};
	Reader reader{text, 0, {}, 0};
	bool ok = reader.Value(out);
	reader.Space();
	if (ok && reader.at != text.size())
		ok = reader.Fail("text after the value");
	if (!ok)
		error = "bad JSON: " + reader.error;
	return ok;
}

const sp::Json &sp::Json::operator[](const std::string &key) const
{
	static const Json null;
	if (type != Type::Object)
		return null;
	auto it = object.find(key);
	return it == object.end() ? null : it->second;
}

std::string sp::Json::Str(const std::string &key) const
{
	const Json &value = (*this)[key];
	return value.type == Type::String ? value.string : "";
}

double sp::Json::Num(const std::string &key) const
{
	const Json &value = (*this)[key];
	return value.type == Type::Number ? value.number : 0;
}

bool sp::Json::Bool(const std::string &key) const
{
	const Json &value = (*this)[key];
	return value.type == Type::Bool && value.boolean;
}
